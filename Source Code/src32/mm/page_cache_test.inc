// ShellBridge only. Walk the actual intrusive indexes without recursion.
extern "C" u32 disk_io_counts[3];
namespace {
bool validTree(Index& tree) {
  u32 visited = 0;
  Link* p = tree.root;
  if (!p) { return tree.count == 0; }
  if (p->parent) { return false; }
  while (p->left) { p = p->left; }
  Link* prior = nullptr;
  while (p) {
    if (++visited > tree.count || (prior && !(prior->key < p->key)) ||
        (p->left && p->left->parent != p) || (p->right && p->right->parent != p) ||
        balance(p) < -1 || balance(p) > 1 ||
        p->height != 1 + (balance(p) > 0 ? height(p->left) : height(p->right))) { return false; }
    prior = p;
    if (p->right) {
      p = p->right;
      while (p->left) { p = p->left; }
    } else {
      while (p->parent && p == p->parent->right) { p = p->parent; }
      p = p->parent;
    }
  }
  return visited == tree.count;
}
bool validQueue(Queue& q, bool hot) {
  Entry* prev = nullptr;
  u32 seen = 0;
  for (Entry* p = q.head; p; p = p->next) {
    if (++seen > q.count || p->prev != prev || p->pins || p->hot != hot ||
        !p->high || store.pages.find(p->key) != p ||
        store.files.find(p->owner->key) != p->owner) { return false; }
    prev = p;
  }
  return seen == q.count && prev == q.tail;
}
bool validIndexes() {
  return validTree(store.files) && validTree(store.pages) &&
         validQueue(store.high.cold, false) && validQueue(store.high.hot, true) &&
         store.high.resident == store.pages.count &&
         store.high.cold.count + store.high.hot.count == store.pages.count;
}
bool add(File f, u64 i) { return publish(f, i, &i, sizeof(i)); }
bool touch(File f, u64 i) {
  Pin pin;
  return try_get(f, i, pin) == Probe::Hit;
}
#define CACHE_CHECK(x) do { if (!(x)) { return __LINE__; } } while (false)

u32 exercise(u32 id) {
  const File a{1, 17}, b{2, 17};
  Pin pin;
  if (id == 1) {
    const u64 far = (1ull << 48) + 3;
    CACHE_CHECK(add(a, far) && add(a, 3) && add(b, far));
    const u64 serial = store.lookup(a)->serial;
    invalidate(a);
    CACHE_CHECK(!touch(a, far) && touch(b, far) && add(a, far));
    CACHE_CHECK(store.lookup(a)->serial != serial && store.retired == 1);
    CACHE_CHECK(clean_stale() && clean_stale() && !clean_stale());
    CACHE_CHECK(!store.pages.find({serial, far}) && touch(a, far) && validIndexes());
  } else if (id == 2) {
    u32 seed = 39891;
    for (u32 pass = 0; pass < 2; ++pass) {
      for (u32 i = 0; i < 192; ++i) {
        seed = seed * 1664525u + 1013904223u;
        const u32 n = pass ? (seed >> 16) % 192 : i;
        CACHE_CHECK(add({1, n + 1}, n) && validIndexes());
      }
      CACHE_CHECK(stats().pageHeight <= 11 && stats().fileHeight <= 11);
      for (u32 i = 0; i < 192; ++i) {
        invalidate({1, (i * 73) % 192 + 1});
        while (clean_stale()) {}
        CACHE_CHECK(validIndexes());
      }
      CACHE_CHECK(!stats().metadataPages);
    }
  } else if (id == 3) {
    store.low.limit = 1;
    store.high.limit = 0;
    CACHE_CHECK(add(a, 9) && try_get(a, 9, pin) == Probe::Hit);
    const phys_t page = pin.page();
    CACHE_CHECK(!page_free(page) && !kpage_free(phys_to_virt(page)) && !page_free_kernel_stack(page));
    Pin other;
    CACHE_CHECK(try_get(a, 9, other) == Probe::Hit && other.page() == page);
    invalidate(a);
    CACHE_CHECK(!touch(a, 9) && clean_stale() && clean_stale() && !clean_stale());
    CACHE_CHECK(pin.release() && !pin.release() && !evict(false));
    auto* bytes = static_cast<u8*>(kmap(other.page()));
    bool ok = bytes[0] == 9;
    for (u32 i = 1; i < PAGE_SIZE; ++i) { ok &= !bytes[i]; }
    kunmap(bytes);
    CACHE_CHECK(ok && other.release() && !freeCacheFrame(page) && !store.retired);
  } else if (id == 4) {
    for (u32 i = 0; i < 3; ++i) { CACHE_CHECK(add(a, i) && touch(a, i)); }
    for (u32 i = 3; i < 35; ++i) { CACHE_CHECK(add(a, i) && validIndexes()); }
    CACHE_CHECK(stats().high.protectedPages == 3 && stats().high.probation == 1);
    CACHE_CHECK(!touch(a, 33) && touch(a, 0) && touch(a, 1) && touch(a, 2));
    u8* page = try_scratch();
    CACHE_CHECK(page);
    memset(page, 0, PAGE_SIZE);
    for (u32 i = 40; i < 72; ++i) {
      bool ok = publish(a, i, page, PAGE_SIZE, 512);
      if (!ok) { release_scratch(page); return __LINE__; }
      for (u32 n = 1; n < 8; ++n) {
        Pin piece;
        if (try_get(a, i, piece, true) != Probe::Hit) { release_scratch(page); return __LINE__; }
        piece.record_read(n * 512, 512);
      }
    }
    release_scratch(page);
    CACHE_CHECK(touch(a, 0) && touch(a, 1) && touch(a, 2));
    while (evict(true)) {}
    store.low.limit = 6;
    store.high.limit = 2;
    for (u32 i = 0; i < 8; ++i) { CACHE_CHECK(add(a, i)); }
    CACHE_CHECK(store.low.resident == 6 && store.high.resident == 2);
    for (u32 i = 0; i < 8; ++i) { CACHE_CHECK(add(b, i)); }
    for (u32 i = 0; i < 8; ++i) { CACHE_CHECK(touch(b, i) && !touch(a, i)); }
  } else if (id == 5) {
    Pin held[4];
    for (u32 i = 0; i < 4; ++i) { CACHE_CHECK(add(a, i) && touch(a, i)); }
    CACHE_CHECK(store.high.cold.tail && store.high.cold.tail->key.second == 0);
    for (u32 i = 0; i < 4; ++i) { CACHE_CHECK(try_get(a, i, held[i]) == Probe::Hit); }
    CACHE_CHECK(!evict(true) && !add(b, 0) && stats().high.held() == 4);
    MaintenanceBudget budget{};
    budget.begin(memory_maintenance_stats);
    budget.turn();
    CACHE_CHECK(reclaim(Pressure::Global, budget) == Progress::Empty &&
                reclaim(Pressure::Low, budget) == Progress::Empty &&
                reclaim(Pressure::High, budget) == Progress::Empty && !budget.used);
    CACHE_CHECK(held[1].release() && !store.high.cold.count);
    const u32 deferred = reclaimed.deferred;
    CACHE_CHECK(budget.tree(29) && reclaim(Pressure::High, budget) == Progress::Pending);
    CACHE_CHECK(reclaimed.deferred > deferred && stats().high.resident == 4);
    budget.finish();
    CACHE_CHECK(evict(true) && !touch(a, 1));
    CACHE_CHECK(add(b, 0));
  } else {
    CACHE_CHECK(add(a, 3));
    const u32 before = free_pages, reads = disk_io_counts[0], writes = disk_io_counts[1];
    const u32 flushes = disk_io_counts[2], epoch = highReleaseEpoch();
    const u32 lowEpoch = lowReleaseEpoch(), passes = task_schedule_stats.passes;
    store.busy = true;
    Probe conflict = try_get(a, 3, pin);
    store.busy = false;
    CACHE_CHECK(conflict == Probe::WouldBlock && !pin.page());
    CACHE_CHECK(try_get(a, 4, pin) == Probe::WouldBlock && !pin.page());
    CACHE_CHECK(try_get(a, 3, pin) == Probe::Hit && pin.page());
    CACHE_CHECK(try_get(b, 3, pin) == Probe::Invalid && pin.release());
    CACHE_CHECK(free_pages == before && highReleaseEpoch() == epoch && lowReleaseEpoch() == lowEpoch &&
                task_schedule_stats.passes == passes &&
                disk_io_counts[0] == reads && disk_io_counts[1] == writes && disk_io_counts[2] == flushes);
  }
  return 0;
}
}
u32 test(u32 id) {
  const Stats initial = stats();
  CACHE_CHECK(!initial.metadataPages && initial.high.limit >= 192 && initial.low.limit);
  const u32 before = free_pages, low = page_pool_low().free, high = page_pool_high().free;
  store.low.limit = 0;
  store.high.limit = id == 2 ? 192 : 4;
  u32 line = exercise(id);
  while (evict(true) || evict(false)) {}
  store.low.limit = initial.low.limit;
  store.high.limit = initial.high.limit;
  if (line) { return line; }
  CACHE_CHECK(!store.metadata.used && !store.retired && !store.files.count && !store.pages.count);
  CACHE_CHECK(before == free_pages && low == page_pool_low().free && high == page_pool_high().free);
  return 0;
}
#undef CACHE_CHECK

bool testWindow(u32 limit) {
  static u32 high, low;
  if (store.pages.count) { return false; }
  if (limit) {
    if (high || limit > store.high.limit) { return false; }
    high = store.high.limit;
    low = store.low.limit;
    store.high.limit = limit;
    store.low.limit = 0;
  } else if (high) {
    store.high.limit = high;
    store.low.limit = low;
    high = low = 0;
  }
  return true;
}
bool testFill(u32 count) {
  if (count > 64) { return false; }
  const File file{~0ull, 1};
  const u32 base = store.pages.count;
  for (u32 i = 0; i < count; ++i) {
    if (!add(file, base + i)) { return false; }
  }
  return true;
}
