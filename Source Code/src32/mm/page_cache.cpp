#include "page_cache.h"
#include "page_internal.h"
#include "maintenance.h"
#include "addr.h"
#include "kmap.h"
#include "../lib/kstring.h"
#include "../panic.h"
#include "../klog.h"
#ifdef PAVONIS_SHELL_BRIDGE
#include "../task/schedule.h"
#endif

struct CacheStorage {};
void* operator new(decltype(sizeof(0)), void* p, CacheStorage) noexcept { return p; }

namespace mm::cache {
ReclaimStats reclaimed;
#ifdef PAVONIS_SHELL_BRIDGE
Failure failure;
u32 bypasses;
#endif
namespace {
struct Key {
  u64 first, second;
  bool operator<(Key b) const {
    return first < b.first || (first == b.first && second < b.second);
  }
};

// Both indexes own links, never payloads. Transplant the successor on erase:
// pins and replacement queues must keep pointing at the same entry.
struct Link {
  Key key;
  Link *parent, *left, *right;
  u32 height;
};
u32 height(const Link* p) { return p ? p->height : 0; }
void update(Link* p) {
  u32 a = height(p->left), b = height(p->right);
  p->height = 1 + (a > b ? a : b);
}
i32 balance(Link* p) { return (i32)height(p->left) - (i32)height(p->right); }

struct Index {
  Link* root;
  u32 count, comparisons;

  Link* lower(Key key) {
    Link* best = nullptr;
    for (Link* p = root; p;) {
      ++comparisons;
      if (p->key < key) { p = p->right; }
      else { best = p; p = p->left; }
    }
    return best;
  }
  Link* find(Key key) {
    Link* p = lower(key);
    return p && !(key < p->key) ? p : nullptr;
  }
  void replace(Link* old, Link* next) {
    Link* parent = old->parent;
    if (!parent) { root = next; }
    else if (parent->left == old) { parent->left = next; }
    else { parent->right = next; }
    if (next) { next->parent = parent; }
  }
  Link* rotate(Link* p, bool left) {
    Link*& edge = left ? p->right : p->left;
    Link* pivot = edge;
    Link*& middle = left ? pivot->left : pivot->right;
    replace(p, pivot);
    edge = middle;
    if (edge) { edge->parent = p; }
    middle = p;
    p->parent = pivot;
    update(p);
    update(pivot);
    return pivot;
  }
  void fix(Link* p) {
    while (p) {
      update(p);
      if (balance(p) > 1) {
        if (balance(p->left) < 0) { rotate(p->left, true); }
        p = rotate(p, false);
      } else if (balance(p) < -1) {
        if (balance(p->right) > 0) { rotate(p->right, false); }
        p = rotate(p, true);
      }
      p = p->parent;
    }
  }
  void insert(Link* p, Key key) {
    Link** edge = &root;
    Link* parent = nullptr;
    while (*edge) {
      parent = *edge;
      edge = key < parent->key ? &parent->left : &parent->right;
    }
    *p = {key, parent, nullptr, nullptr, 1};
    *edge = p;
    ++count;
    fix(parent);
  }
  void erase(Link* p) {
    Link* start = p->parent;
    if (!p->left || !p->right) {
      replace(p, p->left ? p->left : p->right);
    } else {
      Link* next = p->right;
      while (next->left) { next = next->left; }
      if (next->parent == p) { start = next; }
      else {
        start = next->parent;
        replace(next, next->right);
        next->right = p->right;
        next->right->parent = next;
      }
      replace(p, next);
      next->left = p->left;
      next->left->parent = next;
    }
    --count;
    fix(start);
  }
};

void returnFrame(phys_t page) {
  if (!freeCacheFrame(page)) { panic("cache frame ownership", page, 0); }
}

// Direct-mapped slot pages share one budget. Only non-full pages are linked.
struct Budget { u32 limit, used; };
template<class T> struct Arena {
  union Slot { Slot* next; T value; };
  // Track fully unpinned slot pages separately. Low pressure can drain one
  // such page without scanning high pages or repeatedly visiting pinned slots.
  struct Header {
    Header *prev, *next;
    Slot* free;
    u32 used, pinned;
    Header *older, *newer;
    u32 live[3];
  };
  static constexpr u32 Capacity = (PAGE_SIZE - sizeof(Header)) / sizeof(Slot);
  static_assert(Capacity <= 96);
  Header *head, *candidate;
  static inline __attribute__((always_inline)) Header* header(T* value) {
    return static_cast<Header*>(phys_to_virt(page_floor(virt_to_phys(value))));
  }
  static inline __attribute__((always_inline)) Slot* slots(Header* h) { return reinterpret_cast<Slot*>(h + 1); }
  void offer(Header* h) {
    h->older = nullptr;
    h->newer = candidate;
    if (candidate) { candidate->older = h; }
    candidate = h;
  }
  void withdraw(Header* h) {
    if (h->older) { h->older->newer = h->newer; }
    else { candidate = h->newer; }
    if (h->newer) { h->newer->older = h->older; }
  }
  void pin(T* value) {
    Header* h = header(value);
    if (!h->pinned++) { withdraw(h); }
  }
  void unpin(T* value) {
    Header* h = header(value);
    if (!--h->pinned) { offer(h); }
  }
  T* firstIdle() const {
    if (!candidate) { return nullptr; }
    for (u32 i = 0; i < 3; ++i) {
      u32 mask = candidate->live[i];
      if (mask) { return &slots(candidate)[32 * i + __builtin_ctz(mask)].value; }
    }
    panic("empty cache metadata candidate", candidate->used, 0);
    return nullptr;
  }
  void link(Header* h) {
    h->prev = nullptr;
    h->next = head;
    if (head) { head->prev = h; }
    head = h;
  }
  void unlink(Header* h) {
    if (h->prev) { h->prev->next = h->next; }
    else { head = h->next; }
    if (h->next) { h->next->prev = h->prev; }
  }
  T* take(Budget& budget) {
    if (!head) {
      if (budget.used >= budget.limit) { return nullptr; }
      phys_t frame = tryCacheFrame(false);
      if (!frame) { return nullptr; }
      ++budget.used;
      auto* h = new(phys_to_virt(frame), CacheStorage{}) Header{};
      auto* slots = reinterpret_cast<Slot*>(h + 1);
      for (u32 i = 0; i < Capacity; ++i) {
        auto* s = new(slots + i, CacheStorage{}) Slot{h->free};
        h->free = s;
      }
      link(h);
      offer(h);
    }
    Slot* s = head->free;
    const u32 index = s - slots(head);
    head->live[index / 32] |= 1u << (index % 32);
    head->free = s->next;
    ++head->used;
    if (!head->free) { unlink(head); }
    return new(&s->value, CacheStorage{}) T{};
  }
  void give(T* value, Budget& budget) {
    auto* h = header(value);
    if (!h->free) { link(h); }
    auto* s = reinterpret_cast<Slot*>(value);
    const u32 index = s - slots(h);
    h->live[index / 32] &= ~(1u << (index % 32));
    s->next = h->free;
    h->free = s;
    if (!--h->used) {
      withdraw(h);
      unlink(h);
      --budget.used;
      returnFrame(virt_to_phys(h));
    }
  }
};

struct Record : Link {
  u64 serial;
  u32 pages;
  bool stale, drained;
  Record *prev, *next;
  u64 cursor;
};
}
struct Entry : Link {
  Record* owner;
  Entry *prev, *next;
  phys_t frame;
  u32 pins;
  bool high, hot;
  u16 readEnd;
};
namespace {
struct Queue {
  Entry *head, *tail;
  u32 count;
  void push(Entry* p) {
    p->prev = nullptr;
    p->next = head;
    if (head) { head->prev = p; }
    else { tail = p; }
    head = p;
    ++count;
  }
  void remove(Entry* p) {
    if (p->prev) { p->prev->next = p->next; }
    else { head = p->next; }
    if (p->next) { p->next->prev = p->prev; }
    else { tail = p->prev; }
    p->prev = p->next = nullptr;
    --count;
  }
};
struct Pool {
  u32 limit, resident;
  Queue cold, hot;
  PoolStats stats() const { return {limit, resident, cold.count, hot.count}; }
  Queue& queue(Entry* p) { return p->hot ? hot : cold; }
  void put(Entry* p) {
    queue(p).push(p);
    if (hot.count > limit * 3 / 4) {
      Entry* demoted = hot.tail;
      hot.remove(demoted);
      demoted->hot = false;
      cold.push(demoted);
    }
  }
};
}

// Shared only by non-preemptive kernel paths. No IRQ entry, sleeping lock,
// backend callback or user access is permitted inside a cache operation.
class Store {
public:
  Index files, pages;
  Arena<Record> records;
  Arena<Entry> entries;
  Budget metadata;
  Pool low, high;
  Record* stale;
  u64 last;
  u32 retired, hits, misses;
  i32 replacementBalance;
  bool busy;

  Pool& pool(bool upper) { return upper ? high : low; }
  Record* lookup(File f) {
    return static_cast<Record*>(files.find({f.mount, f.key}));
  }
  Entry* entry(Record* r, u64 index) {
    return r ? static_cast<Entry*>(pages.find({r->serial, index})) : nullptr;
  }
  void erase(Entry* p) {
    Pool& source = pool(p->high);
    Record* r = p->owner;
    pages.erase(p);
    --source.resident;
    returnFrame(p->frame);
    entries.give(p, metadata);
    if (--r->pages) { return; }
    if (r->stale) {
      if (!r->drained) { detach(r); }
      --retired;
    } else { files.erase(r); }
    records.give(r, metadata);
  }
  bool evictOne(Pool& source) {
    Queue& q = source.cold.tail ? source.cold : source.hot;
    Entry* p = q.tail;
    if (!p) { return false; }
    q.remove(p);
    erase(p);
    return true;
  }
  void retire(File file) {
    Record* r = lookup(file);
    if (!r) { return; }
    files.erase(r);
    r->stale = true;
    r->next = stale;
    if (stale) { stale->prev = r; }
    stale = r;
    ++retired;
  }
  void detach(Record* r) {
    if (r->prev) { r->prev->next = r->next; }
    else { stale = r->next; }
    if (r->next) { r->next->prev = r->prev; }
    r->drained = true;
  }
  bool clean() {
    Record* r = stale;
    if (!r) { return false; }
    auto* p = static_cast<Entry*>(pages.lower({r->serial, r->cursor}));
    if (!p || p->owner != r) { detach(r); return true; } // last pin will erase
    if (p->pins) {
      if (p->key.second == ~0ull) { detach(r); return true; }
      r->cursor = p->key.second + 1;
    } else {
      pool(p->high).queue(p).remove(p);
      erase(p);
    }
    return true;
  }
  Probe get(File f, u64 index, Pin& out, bool deferPromotion) {
    if (!f.mount || !f.key || out.entry_) { return Probe::Invalid; }
    if (busy) { return Probe::WouldBlock; }
    Entry* p = entry(lookup(f), index);
    if (!p || p->pins == ~0u) { ++misses; return Probe::WouldBlock; }
    if (!p->pins) {
      pool(p->high).queue(p).remove(p);
      entries.pin(p);
    }
    ++p->pins;
    if (!deferPromotion) { p->hot = true; }
    out.entry_ = p;
    ++hits;
    return Probe::Hit;
  }
  void drop(Entry* p) {
    if (--p->pins) { return; }
    entries.unpin(p);
    if (p->owner->stale) { erase(p); }
    else { pool(p->high).put(p); }
  }
  phys_t allocate(bool upper) {
    Pool& target = pool(upper);
    return target.resident < target.limit ? tryCacheFrame(upper) : PHYS_NULL;
  }
  phys_t obtain(bool& upper) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (failure == Failure::Frame) { ++bypasses; return PHYS_NULL; }
#endif
    upper = true;
    phys_t frame = allocate(true);
    if (frame) { return frame; }
    upper = false;
    frame = allocate(false);
    if (frame) { return frame; }
    // Growth can also stop one frame above a watermark. Reuse a frame
    // without crossing that boundary. Weight turns by resident pages.
    const i32 hi = high.resident, lo = low.resident;
    if (replacementBalance > hi || replacementBalance < -lo) { replacementBalance = 0; }
    const bool preferHigh = replacementBalance >= 0;
    for (u32 i = 0; i < 2; ++i) {
      upper = i ? !preferHigh : preferHigh;
      if ((upper ? page_watermark_high() : page_watermark_low()) != PageWatermark::Normal ||
          !evictOne(pool(upper))) { continue; }
      if (!i) { replacementBalance += upper ? -lo : hi; }
      return allocate(upper);
    }
    return PHYS_NULL;
  }
  bool fill(File f, u64 index, const void* data, u32 length, u32 readEnd) {
    if (readEnd > length) { return false; }
    if (!f.mount || !f.key || !data || !length || length > PAGE_SIZE ||
        page_watermark_low() != PageWatermark::Normal || page_watermark() != PageWatermark::Normal) { return false; }
    if (entry(lookup(f), index)) { return true; }
    bool upper;
    phys_t frame = obtain(upper);
    if (!frame) { return false; }
    // Eviction may have removed the last page and its file record.
    Record* r = lookup(f);
    Entry* p = nullptr;
#ifdef PAVONIS_SHELL_BRIDGE
    if (failure == Failure::Metadata) { ++bypasses; }
    else
#endif
    { p = entries.take(metadata); }
    if (!p) { returnFrame(frame); return false; }
    if (!r) {
      if (last == ~0ull || !(r = records.take(metadata))) {
        entries.give(p, metadata);
        returnFrame(frame);
        return false;
      }
      r->serial = ++last;
      files.insert(r, {f.mount, f.key});
    }
    u8* bytes = static_cast<u8*>(kmap(frame));
    memcpy(bytes, data, length);
    memset(bytes + length, 0, PAGE_SIZE - length);
    kunmap(bytes);
    p->readEnd = readEnd;
    p->frame = frame;
    p->high = upper;
    p->owner = r;
    ++r->pages;
    pages.insert(p, {r->serial, index});
    Pool& target = pool(upper);
    ++target.resident;
    target.put(p);
    return true;
  }
};

static Store store;

static Entry* oldest(Pool& pool) {
  return pool.cold.tail ? pool.cold.tail : pool.hot.tail;
}
static Entry* victim(Pressure target) {
  if (target == Pressure::High) { return oldest(store.high); }
  if (target == Pressure::Low) {
    if (Entry* p = oldest(store.low)) { return p; }
    return store.entries.firstIdle();
  }
  if (page_watermark_low() != PageWatermark::Normal) {
    if (Entry* p = oldest(store.low)) { return p; }
  }
  if (Entry* p = oldest(store.high)) { return p; }
  return oldest(store.low);
}
bool reclaimable(Pressure target) { return victim(target) != nullptr; }

Progress reclaim(Pressure target, MaintenanceBudget& budget) {
  Entry* p = victim(target);
  if (!p) { return Progress::Empty; }
  ++reclaimed.turns;
  Record* r = p->owner;
  // Two tall trees may not fit in a single round. Detach the final file
  // identity first. Its idle page stays reclaimable in the original queue.
  const bool detach = r->pages == 1 && !r->stale;
  if (!budget.tree(height(detach ? store.files.root : store.pages.root))) {
    ++reclaimed.deferred;
    return Progress::Pending;
  }
  if (detach) {
    store.retire({r->key.first, r->key.second});
    return Progress::Pending;
  }
  const u32 metadata = store.metadata.used;
  const bool upper = p->high;
  store.pool(upper).queue(p).remove(p);
  store.erase(p);
  const u32 returned = metadata - store.metadata.used;
  reclaimed.metadata += returned;
  reclaimed.releasedLow += returned + !upper;
  reclaimed.releasedHigh += upper;
  if (target == Pressure::Low && upper && !returned) { return Progress::Pending; }
  return Progress::Released;
}

void init() {
  const u32 low = page_pool_low().published, high = page_pool_high().published;
  store.metadata.limit = low / 128;
  // One file per page is the most expensive distribution.
  const u32 capacity = (store.metadata.limit / 2) *
      (Arena<Entry>::Capacity < Arena<Record>::Capacity ? Arena<Entry>::Capacity : Arena<Record>::Capacity);
  // Reserve accounting headroom for the low-pool fallback, not actual frames.
  // Allocation still tries the high pool first.
  store.low.limit = low / 32 < capacity ? low / 32 : capacity;
  const u32 left = capacity - store.low.limit;
  store.high.limit = high / 8 < left ? high / 8 : left;
  pr_debug("CACHE published low/high="); pr_debug_hex(low); pr_debug("/"); pr_debug_hex(high);
  pr_debug(" limit low/high/meta="); pr_debug_hex(store.low.limit); pr_debug("/");
  pr_debug_hex(store.high.limit); pr_debug("/"); pr_debug_hex(store.metadata.limit);
  pr_debug(" bytes record/entry="); pr_debug_hex(sizeof(Record)); pr_debug("/");
  pr_debug_hex(sizeof(Entry)); pr_debug("\n");
}
Stats stats() {
  return {store.low.stats(), store.high.stats(), store.metadata.limit, store.metadata.used,
          store.files.count, store.retired, store.hits, store.misses,
          store.files.comparisons + store.pages.comparisons, height(store.files.root), height(store.pages.root)};
}
phys_t Pin::page() const { return entry_ ? entry_->frame : PHYS_NULL; }
bool Pin::release() {
  if (!entry_) { return false; }
  store.drop(entry_);
  entry_ = nullptr;
  return true;
}
void Pin::record_read(u32 within, u32 bytes) {
  // Count a contiguous sequence of partial copies as one access. A repeated
  // read at the same nonzero offset is still genuine reuse.
  if (!within || within != entry_->readEnd) { entry_->hot = true; }
  entry_->readEnd = within + bytes;
}
Probe try_get(File f, u64 index, Pin& out, bool deferPromotion) {
  return store.get(f, index, out, deferPromotion);
}
bool publish(File f, u64 index, const void* bytes, u32 length, u32 readEnd) {
  if (store.busy) { return false; }
  store.busy = true;
  bool ok = store.fill(f, index, bytes, length, readEnd);
  store.busy = false;
  return ok;
}
void invalidate(File file) { store.retire(file); }
bool evict(bool high) { return store.evictOne(store.pool(high)); }
bool clean_stale() { return store.clean(); }
bool cleanup_pending() { return store.stale != nullptr; }
void cleanup_step(MaintenanceBudget& budget) {
  // Retired records no longer need a file-tree mutation. One lower_bound
  // and at most one page removal; the last pin owns any skipped entry.
  if (store.stale && budget.tree(height(store.pages.root))) { store.clean(); }
}
u8* try_scratch() {
  const phys_t frame = tryCacheFrame(false);
  return frame ? static_cast<u8*>(phys_to_virt(frame)) : nullptr;
}
void release_scratch(u8* page) { returnFrame(virt_to_phys(page)); }

#ifdef PAVONIS_SHELL_BRIDGE
#include "page_cache_test.inc"
#endif
}
