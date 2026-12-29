#include "page_internal.h"
#include "addr.h"
#include "../boot-handoff.h"
#include "e820.h"
#include "kmap.h"
#include "paging.h"
#include "test_fault.h"
#include "../klog.h"
#include "../lib/kstring.h"
#include "../panic.h"

u32 free_pages;
u32 phys_pfn_end;

namespace {
constexpr u32 E820Max = 32;
constexpr u32 LowStart = BOOT_POOL_START / PAGE_SIZE;
constexpr u32 BootEnd = BOOT_IDENTITY_BYTES / PAGE_SIZE;
static_assert(LowStart > mm::BuddyZone::NoPfn,
              "PFN zero is not a managed page");
static_assert(mm::MaxContiguousAllocPages <= (1u << mm::BuddyZone::MaxOrder) &&
                  !(mm::MaxContiguousAllocPages & (mm::MaxContiguousAllocPages - 1)),
              "heap limit must be a buddy order");

BootRange ranges[E820Max];
u32 range_count;
u32 system_first, system_end;
mm::PageFrame* page_frames;
u32 metadata_pfn, metadata_pages, published_pages;
mm::BuddyZone low, high;
u32 high_release_epoch;
u32 low_release_epoch;
bool logged_extended_allocation, logged_high_allocation;

struct Watermarks {
  u32 criticalBelow, normalAbove;

  static Watermarks forPages(u32 published) {
    // Non-PAE bounds the count to 1 Mi pages; both products fit u32.
    return {(published * 5 + 99) / 100, published * 15 / 100};
  }

  mm::PageWatermark classify(u32 available) const {
    if (available < criticalBelow) {
      return mm::PageWatermark::Critical;
    }
    return available <= normalAbove ? mm::PageWatermark::Low
                                    : mm::PageWatermark::Normal;
  }
};

Watermarks watermarks, low_watermarks, high_watermarks;
bool watermarks_ready;
#ifdef PAVONIS_SHELL_BRIDGE
Watermarks test_watermarks, test_low_watermarks, test_high_watermarks;
bool test_watermarks_active, test_pool_watermarks_active;
const u32* test_watermarks_owner;
#endif
}  // namespace

static void read_boot_memory_map();
static u32 find_boot_metadata(u32 boot_end);
static void publish_pages(mm::BuddyZone& zone, u32 first);

/*
  启动步骤 B5，在临时分页开启后建立初始物理页池。
  读取 loader 保存的 E820 表，在临时映射内预留连续页存放 PageFrame 数组。
  先将所有页标为 Reserved，再把启动 low 池中可用且未被元数据占用的页加入 buddy。
*/
void page_init(void) {
  read_boot_memory_map();
  const auto& boot = boot_handoff();
#if PAVONIS_RAM_ONLY
  if (boot.slot != 0xffffffffu) panic("RAM boot requires memory handoff",boot.slot,boot.address);
#endif
  if (boot.slot == 0xffffffffu) {
    if (boot.address < BOOT_POOL_START || boot.address >= BOOT_DIRECT_END ||
        !boot.bytes || ((boot.address | boot.bytes) & (PAGE_SIZE - 1)) ||
        boot.bytes > BOOT_DIRECT_END - boot.address)
      panic("Invalid BIOS system memory",boot.address,boot.bytes);
    system_first = boot.address / PAGE_SIZE;
    system_end = system_first + boot.bytes / PAGE_SIZE;
    for (u32 pfn = system_first; pfn < system_end; ++pfn)
      if (!e820_page_usable(ranges,range_count,pfn))
        panic("BIOS system outside usable RAM",pfn,0);
  } else if (boot.slot >= 4 || boot.address) {
    panic("Invalid ATA boot handoff",boot.slot,boot.address);
  }
  metadata_pages =
      (phys_pfn_end * sizeof(mm::PageFrame) + PAGE_SIZE - 1) / PAGE_SIZE;
  const u32 boot_end = phys_pfn_end < BootEnd ? phys_pfn_end : BootEnd;
  metadata_pfn = find_boot_metadata(boot_end);
  page_frames =
      static_cast<mm::PageFrame*>(phys_to_virt(metadata_pfn * PAGE_SIZE));
  for (u32 pfn = 0; pfn < phys_pfn_end; ++pfn) {
    page_frames[pfn].reset(mm::PageState::Reserved);
  }

  low = {page_frames + LowStart, LowStart, boot_end, 0, 0, {}};
  publish_pages(low, LowStart);

  pr_debug("PAGE metadata base=");
  pr_debug_hex(metadata_pfn * PAGE_SIZE);
  pr_debug(" pages=");
  pr_debug_hex(metadata_pages);
  pr_debug(" phys_pfn_end=");
  pr_debug_hex(phys_pfn_end);
  pr_debug("\n");
}

static void read_boot_memory_map() {
  const u32 count =
      *static_cast<volatile u16*>(phys_to_virt(E820_COUNT_ADDRESS));
  const auto* map =
      static_cast<const E820Entry*>(phys_to_virt(E820_TABLE_ADDRESS));
  if (!count || count > E820Max) {
    panic("Invalid E820 memory map", count, 0);
  }
#if PAVONIS_RAM_ONLY && PAVONIS_SERIAL_LOG
  // Loader rejects an unfinished map. Count raw records before non-PAE clipping.
  pr_debug("PAGE E820 entries=");
  pr_debug_hex(count);
  pr_debug("\n");
#endif
  for (u32 i = 0; i < count; ++i) {
    BootRange range;
    if (e820_range(&map[i], &range)) {
      ranges[range_count++] = range;
      if (range.type == 1 && range.end_pfn > phys_pfn_end) {
        phys_pfn_end = range.end_pfn;
      }
    }
  }
}

/* 启动阶段 B6
  The metadata must fit in one usable span inside the bootstrap mapping.
*/
static u32 find_boot_metadata(u32 boot_end) {
  u32 consecutive_pages = 0;
  for (u32 pfn = LowStart; pfn < boot_end; ++pfn) {
    if ((pfn >= system_first && pfn < system_end) || !e820_page_usable(ranges, range_count, pfn)) {
      consecutive_pages = 0;
    } else if (++consecutive_pages == metadata_pages) {
      return pfn + 1 - consecutive_pages;
    }
  }
  panic("page_init: No boot space for page metadata", phys_pfn_end,
        metadata_pages);
  return 0;
}

static bool is_pool_page(u32 pfn) {
  return (pfn < system_first || pfn >= system_end) &&
         (pfn < metadata_pfn || pfn >= metadata_pfn + metadata_pages) &&
         e820_page_usable(ranges, range_count, pfn);
}

/*
  启动阶段 B7
  扫描 [first, zone.end) 内尚未纳入页池的 PFN，筛出 E820 标为可用且未被 PageFrame 数组占用的页。
  将连续区间交给 BuddyZone::addFreeRange()，把页标为 Free 并加入 buddy 空闲链表。
  按新增页数更新该池的已发布页数，以及全局空闲页数和已发布页数。
*/
static void publish_pages(mm::BuddyZone& zone, u32 first) {
  const u32 before = zone.freeCount;
  while (first < zone.end) {
    if (!is_pool_page(first)) {
      ++first;
      continue;
    }
    u32 last = first + 1;
    while (last < zone.end && is_pool_page(last)) {
      ++last;
    }
    zone.addFreeRange(first, last);
    first = last;
  }
  const u32 added = zone.freeCount - before;
  zone.publishedCount += added;
  free_pages += added;
  published_pages += added;
}

int page_boot_usable(phys_t address) {
  return e820_page_usable(ranges, range_count, address / PAGE_SIZE);
}

static void log_watermarks(const char* label, u32 published,
                           const Watermarks& limits) {
  pr_debug(label);
  pr_debug_hex(published);
  pr_debug(" criticalBelow=");
  pr_debug_hex(limits.criticalBelow);
  pr_debug(" normalAbove=");
  pr_debug_hex(limits.normalAbove);
  pr_debug("\n");
}

/**
 * B13
 *
 *
 */
void page_publish_extended(void) {
  const u32 before = free_pages, boot_end = low.end;
  const u32 direct_end = direct_map_end / PAGE_SIZE;
  low.end = phys_pfn_end < direct_end ? phys_pfn_end : direct_end;
  high = {page_frames + low.end, low.end, phys_pfn_end, 0, 0, {}};
  publish_pages(low, boot_end);
  publish_pages(high, high.start);
  pr_debug("PAGE extended pages=");
  pr_debug_hex(free_pages - before);
  pr_debug("\n");

  watermarks = Watermarks::forPages(published_pages);
  low_watermarks = Watermarks::forPages(low.publishedCount);
  high_watermarks = Watermarks::forPages(high.publishedCount);
  watermarks_ready = true;
  log_watermarks("PAGE watermarks total=", published_pages, watermarks);
  log_watermarks("PAGE watermarks low=", low.publishedCount, low_watermarks);
  log_watermarks("PAGE watermarks high=", high.publishedCount, high_watermarks);
}

// 清零从 page 开始的 count 张连续物理页。直映范围内一次清零，其他页用 KMAP 逐页清零。
// 正式直映建立前，分配器只会交出已被临时页表映射的启动池页。
static void zero_physical_pages(phys_t page, u32 count) {
  if (!direct_map_end ||
      page / PAGE_SIZE + count <= direct_map_end / PAGE_SIZE) {
    memset(phys_to_virt(page), 0, count * PAGE_SIZE);
  } else {
    for (u32 i = 0; i < count; ++i) {
      void* mapped = kmap(page + i * PAGE_SIZE);
      memset(mapped, 0, PAGE_SIZE);
      kunmap(mapped);
    }
  }
}

// 按起始 PFN 选择页池。Buddy 验证整段页的边界、状态和用途后才归还并合并伙伴。
// 归还成功后才更新全局空闲计数和对应池的释放代数。
static bool release_physical_pages(phys_t page, u32 count,
                                   mm::PageState expected_state) {
  if (!count || count > mm::MaxContiguousAllocPages || !page_aligned(page)) {
    return false;
  }
  const u32 pfn = page / PAGE_SIZE;
  mm::BuddyZone& zone = pfn < low.end ? low : high;
  if (!zone.release(pfn, count, expected_state)) {
    return false;
  }
  free_pages += count;
  if (&zone == &high) {
    ++high_release_epoch;
  } else {
    ++low_release_epoch;
  }
  return true;
}

void* kpage_alloc_contiguous(u32 count) {
  if (count > mm::MaxContiguousAllocPages) {
    return nullptr;
  }
  const u32 pfn = low.allocate(count, mm::PageState::Kernel);
  if (!pfn) {
    return nullptr;
  }
  free_pages -= count;
  const phys_t page = pfn * PAGE_SIZE;
  zero_physical_pages(page, count);
  if (page >= BOOT_IDENTITY_BYTES && !logged_extended_allocation) {
    logged_extended_allocation = true;
    pr_debug("PAGE first extended allocation=");
    pr_debug_hex(page);
    pr_debug("\n");
  }
  return phys_to_virt(page);
}

void* kpage_alloc(void) {
  return kpage_alloc_contiguous(1);
}

int kpage_free_contiguous(void* page, u32 count) {
  if (reinterpret_cast<__UINTPTR_TYPE__>(page) / PAGE_SIZE >= low.end) {
    return 0;
  }
  return release_physical_pages(virt_to_phys(page), count, mm::PageState::Kernel);
}

int kpage_free(void* page) {
  return kpage_free_contiguous(page, 1);
}

phys_t page_alloc_kernel_stack() {
  u32 pfn = high.allocate(1, mm::PageState::Stack);
  if (!pfn) { pfn = low.allocate(1, mm::PageState::Stack); }
  if (!pfn) { return PHYS_NULL; }
  --free_pages;
  return pfn * PAGE_SIZE;
}

bool page_free_kernel_stack(phys_t page) {
  return release_physical_pages(page, 1, mm::PageState::Stack);
}

static phys_t allocate_user_page(bool tryHigh) {
  u32 pfn = tryHigh ? high.allocate(1, mm::PageState::Used) : 0;
  if (!pfn) {
    if (mm::page_watermark_low() == mm::PageWatermark::Critical) {
      return PHYS_NULL;
    }
    pfn = low.allocate(1, mm::PageState::Used);
  }
  if (!pfn) {
    return PHYS_NULL;
  }
  --free_pages;
  const phys_t page = pfn * PAGE_SIZE;
  zero_physical_pages(page, 1);
  if (direct_map_end && page >= direct_map_end && !logged_high_allocation) {
    logged_high_allocation = true;
    pr_debug("PAGE first high allocation=");
    pr_debug_hex(page);
    pr_debug("\n");
  }
  return page;
}

phys_t page_alloc(void) {
  return allocate_user_page(true);
}

int page_free(phys_t page) {
  return release_physical_pages(page, 1, mm::PageState::Used);
}

namespace mm {
void BuddyZone::link(u32 pfn, u32 order) {
  PageFrame& head = frame(pfn);
  head.setFreeHead(order);
  head.setNext(heads[order]);
  if (heads[order]) {
    frame(heads[order]).setPrev(pfn);
  }
  heads[order] = pfn;
}

void BuddyZone::unlink(u32 pfn, u32 order) {
  PageFrame& head = frame(pfn);
  const u32 prev = head.prev(), next = head.next();
  if (prev) {
    frame(prev).setNext(next);
  } else {
    heads[order] = next;
  }
  if (next) {
    frame(next).setPrev(prev);
  }
  head.reset(PageState::Free);
}

void BuddyZone::merge(u32 pfn, u32 order) {
  while (order < MaxOrder) {
    const u32 peer = pfn ^ (1u << order);
    if (!contains(peer, 1u << order) || !frame(peer).isFreeHead(order)) {
      break;
    }
    unlink(peer, order);
    pfn = pfn < peer ? pfn : peer;
    ++order;
  }
  link(pfn, order);
}

// Cover an unlisted free interval with the largest aligned blocks that fit.
void BuddyZone::addBlocks(u32 first, u32 last) {
  while (first < last) {
    u32 order = 0;
    while (order < MaxOrder) {
      const u32 nextSize = 2u << order;
      if ((first & (nextSize - 1)) || nextSize > last - first) {
        break;
      }
      ++order;
    }
    merge(first, order);
    first += 1u << order;
  }
}

void BuddyZone::addFreeRange(u32 first, u32 last) {
  for (u32 pfn = first; pfn < last; ++pfn) {
    frame(pfn).reset(PageState::Free);
  }
  addBlocks(first, last);
  freeCount += last - first;
}

u32 BuddyZone::takeAligned(u32 order) {
  for (u32 found = order; found <= MaxOrder; ++found) {
    const u32 pfn = heads[found];
    if (!pfn) {
      continue;
    }
    unlink(pfn, found);
    while (found > order) {
      --found;
      link(pfn + (1u << found), found);
    }
    return pfn;
  }
  return NoPfn;
}

// 对齐块不足时扫描页元数据，找到第一段够长的连续空闲页并返回起始 PFN。
u32 BuddyZone::findContiguousFreePages(u32 count) const {
  u32 consecutive_pages = 0;
  for (u32 pfn = start; pfn < end; ++pfn) {
    if (frame(pfn).state() != PageState::Free) {
      consecutive_pages = 0;
    } else if (++consecutive_pages == count) {
      return pfn + 1 - count;
    }
  }
  return NoPfn;
}

// first 是空闲块头。摘下覆盖 [first, last) 的各个 buddy 块，再归还最后一块的多余尾部。
void BuddyZone::takeContiguousFreePages(u32 first, u32 last) {
  while (first < last) {
    const PageFrame& head = frame(first);
    const u32 order = head.order();
    if (order > MaxOrder || !head.isFreeHead(order)) {
      panic("PAGE free interval without buddy head", first, last);
    }
    unlink(first, order);
    first += 1u << order;
  }
  addBlocks(last, first);
}

u32 BuddyZone::takeExact(u32 count) {
  if (count == 1) {
    return NoPfn;
  }
  const u32 first = findContiguousFreePages(count);
  if (first) {
    takeContiguousFreePages(first, first + count);
  }
  return first;
}

static u32 order_for_count(u32 count) {
  u32 order = 0;
  while ((1u << order) < count) {
    ++order;
  }
  return order;
}

void BuddyZone::markAllocated(u32 first, u32 count, PageState state) {
  for (u32 pfn = first; pfn < first + count; ++pfn) {
    frame(pfn).reset(state);
  }
  freeCount -= count;
}

u32 BuddyZone::allocate(u32 count, PageState state) {
  if (!count || count > freeCount || count > (1u << MaxOrder)) {
    return NoPfn;
  }
  const u32 order = order_for_count(count);
  u32 first = takeAligned(order);
  if (first) {
    addBlocks(first + count, first + (1u << order));
  } else {
    first = takeExact(count);
  }
  if (!first) {
    return NoPfn;
  }

  markAllocated(first, count, state);
  if (state == PageState::Kernel) {
    frame(first).setKernelPageCount(count);
  }
  return first;
}

// Keep the whole aligned block on the fast path. Under fragmentation, take
// only the requested pages and record their actual count for kfree.
u32 BuddyZone::allocateHeap(u32 pages) {
  if (!pages || pages > MaxContiguousAllocPages || pages > freeCount) {
    return NoPfn;
  }
  const u32 order = order_for_count(pages);
  u32 first = takeAligned(order);
  if (first) {
    pages = 1u << order;
  } else {
    first = takeExact(pages);
  }
  if (first) {
    markAllocated(first, pages, PageState::Heap);
    frame(first).setHeapHead(pages);
  }
  return first;
}

u32 BuddyZone::releaseHeap(u32 first) {
  if (!contains(first, 1)) {
    return 0;
  }
  const PageFrame& head = frame(first);
  if (head.state() != PageState::Heap || !head.isHead()) {
    return 0;
  }
  const u32 pages = head.heapPages();
  return pages <= MaxContiguousAllocPages && release(first, pages, PageState::Heap) ? pages
                                                                       : 0;
}

bool BuddyZone::release(u32 first, u32 count, PageState state) {
  if (!count || !contains(first, count)) {
    return false;
  }
  const bool kernel = state == PageState::Kernel;
  const PageFrame& head = frame(first);
  if (kernel && (head.state() != state || head.kernelPageCount() != count)) {
    return false;
  }
  const u32 last = first + count;
  for (u32 pfn = first; pfn < last; ++pfn) {
    const PageFrame& page = frame(pfn);
    if (page.state() != state || page.isSlab() || page.isUserTable() ||
        page.isUserDirectory() ||
        (pfn != first && (page.isHead() || (kernel && page.kernelPageCount())))) {
      return false;
    }
  }
  addFreeRange(first, last);
  return true;
}

static PageWatermark pool_watermark(const BuddyZone& zone,
                                    const Watermarks& limits) {
  if (!watermarks_ready || !zone.publishedCount) {
    return PageWatermark::Normal;
  }
  return limits.classify(zone.freeCount);
}

static const Watermarks& high_limits() {
#ifdef PAVONIS_SHELL_BRIDGE
  if (test_pool_watermarks_active) {
    return test_high_watermarks;
  }
#endif
  return high_watermarks;
}

PageWatermark page_watermark() {
#ifdef PAVONIS_SHELL_BRIDGE
  if (test_watermarks_active) {
    return test_watermarks.classify(free_pages);
  }
#endif
  return watermarks_ready ? watermarks.classify(free_pages)
                          : PageWatermark::Normal;
}

PageWatermark page_watermark_low() {
#ifdef PAVONIS_SHELL_BRIDGE
  if (test_pool_watermarks_active) {
    return pool_watermark(low, test_low_watermarks);
  }
#endif
  return pool_watermark(low, low_watermarks);
}

PageWatermark page_watermark_high() {
  return pool_watermark(high, high_limits());
}

PagePoolStats page_pool_low() {
  return {low.freeCount, low.publishedCount, page_watermark_low()};
}

PagePoolStats page_pool_high() {
  return {high.freeCount, high.publishedCount, page_watermark_high()};
}

phys_t tryCacheFrame(bool highPool) {
  BuddyZone& zone = highPool ? high : low;
  if (!watermarks_ready || !zone.freeCount) { return PHYS_NULL; }
  const Watermarks* pool = highPool ? &high_limits() : &low_watermarks;
  const Watermarks* global = &watermarks;
#ifdef PAVONIS_SHELL_BRIDGE
  if (!highPool && test_pool_watermarks_active) { pool = &test_low_watermarks; }
  if (test_watermarks_active) { global = &test_watermarks; }
#endif
  if (pool->classify(zone.freeCount - 1) != PageWatermark::Normal ||
      global->classify(free_pages - 1) != PageWatermark::Normal) { return PHYS_NULL; }
  const u32 pfn = zone.allocate(1, PageState::Cache);
  if (!pfn) { return PHYS_NULL; }
  --free_pages;
  return pfn * PAGE_SIZE;
}

bool freeCacheFrame(phys_t page) {
  return release_physical_pages(page, 1, PageState::Cache);
}

bool migrationHasHeadroom() {
  return high.freeCount &&
         high_limits().classify(high.freeCount - 1) == PageWatermark::Normal;
}

u32 highReleaseEpoch() {
  return high_release_epoch;
}
u32 lowReleaseEpoch() {
  return low_release_epoch;
}

bool isLowUserPage(phys_t page) {
  const u32 pfn = page / PAGE_SIZE;
  return page && low.contains(pfn, 1) &&
         low.frame(pfn).state() == PageState::Used;
}

phys_t allocMigrationPage() {
  if (!migrationHasHeadroom()) {
    return PHYS_NULL;
  }
  const u32 pfn = high.allocate(1, PageState::Used);
  if (!pfn) {
    return PHYS_NULL;
  }
  --free_pages;
  return pfn * PAGE_SIZE;
}

static PageFrame& pagingFrame(const void* page) {
  const phys_t address = virt_to_phys(page);
  if (!page || !page_aligned(address) || address / PAGE_SIZE >= low.end) {
    panic("Invalid paging frame", address, 0);
  }
  auto& frame = page_frames[address / PAGE_SIZE];
  if (frame.state() != PageState::Kernel || frame.kernelPageCount() != 1 ||
      frame.isSlab() || frame.isHead()) {
    panic("Paging frame ownership", address, 0);
  }
  return frame;
}

void paging_page_claim(void* page, bool directory) {
  auto& frame = pagingFrame(page);
  if (frame.isUserTable() || frame.isUserDirectory()) {
    panic("Paging frame already claimed", reinterpret_cast<u32>(page), 0);
  }
  frame.setPaging(directory);
}
PagingCounts paging_page_counts(const void* page, bool directory) {
  auto& frame = pagingFrame(page);
  if (directory ? !frame.isUserDirectory() : !frame.isUserTable()) {
    panic("Paging frame type", reinterpret_cast<u32>(page), directory);
  }
  return {frame.pagingCount(), frame.pagingLow()};
}
void paging_page_change(void* page, int present, int lowPages, bool directory) {
  auto counts = paging_page_counts(page, directory);
  const int next = static_cast<int>(counts.present) + present;
  const int lowNext = static_cast<int>(counts.low) + lowPages;
  if (next < 0 || next > 1024 || lowNext < 0 || lowNext > next) {
    panic("Paging frame counts", static_cast<u32>(next), static_cast<u32>(lowNext));
  }
  pagingFrame(page).setPagingCounts(static_cast<u32>(next), static_cast<u32>(lowNext));
}
void paging_page_release(void* page, bool directory) {
  if (paging_page_counts(page, directory).present) {
    panic("Release nonempty paging frame", reinterpret_cast<u32>(page), directory);
  }
  pagingFrame(page).clearPaging();
}

void* slab_page_alloc(u32 cache) {
  if (cache >= SlabCacheCount) {
    return nullptr;
  }
  void* page = kpage_alloc();
  if (page) {
    page_frames[virt_to_phys(page) / PAGE_SIZE].setSlab(cache);
  }
  return page;
}

int slab_page_cache(const void* address) {
  const u32 pfn = reinterpret_cast<__UINTPTR_TYPE__>(address) / PAGE_SIZE;
  if (!low.contains(pfn, 1) || !page_frames[pfn].isSlab()) {
    return -1;
  }
  return static_cast<int>(page_frames[pfn].slabCache());
}

bool slab_page_free(void* base, u32 cache) {
  const auto address = reinterpret_cast<__UINTPTR_TYPE__>(base);
  if (!page_aligned(address) || cache >= SlabCacheCount ||
      slab_page_cache(base) != static_cast<int>(cache)) {
    return false;
  }
  const u32 pfn = address / PAGE_SIZE;
  low.addFreeRange(pfn, pfn + 1);
  ++free_pages;
  ++low_release_epoch;
  return true;
}

void* heap_page_alloc(u32 pages) {
  const u32 pfn = low.allocateHeap(pages);
  if (!pfn) {
    return nullptr;
  }
  free_pages -= low.frame(pfn).heapPages();
  return phys_to_virt(pfn * PAGE_SIZE);
}

bool heap_page_free(void* base) {
  const auto address = reinterpret_cast<__UINTPTR_TYPE__>(base);
  if (!page_aligned(address) || !low.contains(address / PAGE_SIZE, 1)) {
    return false;
  }
  const u32 pages = low.releaseHeap(address / PAGE_SIZE);
  free_pages += pages;
  if (pages) {
    ++low_release_epoch;
  }
  return pages != 0;
}
}  // namespace mm

// Count free blocks from the frame map before walking the lists. The two
// views must agree on shape, membership and counts, including free interiors.
u32 mm::BuddyZone::check() const {
  u32 blocks[MaxOrder + 1]{}, free = 0, published = 0;
  for (u32 pfn = start; pfn < end;) {
    const PageFrame& head = frame(pfn);
    const PageState state = head.state();
    if (state == PageState::Kernel) {
      const u32 count = head.kernelPageCount();
      if (!count || count > (1u << MaxOrder) || !contains(pfn, count) ||
          head.isHead() ||
          (count != 1 &&
           (head.isSlab() || head.isUserTable() || head.isUserDirectory()))) {
        panic("PAGE invalid kernel allocation head", pfn, count);
      }
      for (u32 offset = 1; offset < count; ++offset) {
        const PageFrame& tail = frame(pfn + offset);
        if (tail.state() != PageState::Kernel ||
            tail.kernelPageCount() || tail.isHead() || tail.isSlab() ||
            tail.isUserTable() || tail.isUserDirectory()) {
          panic("PAGE invalid kernel allocation interior", pfn, offset);
        }
      }
      published += count;
      pfn += count;
      continue;
    }
    if (state != PageState::Free && state != PageState::Heap) {
      if (head.isHead()) {
        panic("PAGE allocated buddy head", pfn, head.order());
      }
      if (state != PageState::Reserved) {
        ++published;
      }
      ++pfn;
      continue;
    }
    const u32 order = head.order();
    const bool isHeap = state == PageState::Heap;
    const u32 count = isHeap ? head.heapPages() : 1u << order;
    if (!head.isHead() || head.isSlab() || !count || !contains(pfn, count) ||
        (isHeap ? count > MaxContiguousAllocPages
                : order > MaxOrder || (pfn & (count - 1)))) {
      panic("PAGE invalid free block or heap run", pfn, count);
    }
    for (u32 offset = 1; offset < count; ++offset) {
      const PageFrame& tail = frame(pfn + offset);
      if (tail.state() != state || tail.isHead() || tail.isSlab()) {
        panic("PAGE invalid buddy interior", pfn, offset);
      }
    }
    if (state == PageState::Free) {
      const u32 peer = pfn ^ count;
      if (order < MaxOrder && contains(peer, count) &&
          frame(peer).isFreeHead(order)) {
        panic("PAGE unmerged buddy blocks", pfn, peer);
      }
      ++blocks[order];
      free += count;
    }
    published += count;
    pfn += count;
  }

  for (u32 order = 0; order <= MaxOrder; ++order) {
    u32 prev = NoPfn;
    for (u32 pfn = heads[order]; pfn; pfn = frame(pfn).next()) {
      if (!contains(pfn, 1u << order) || !frame(pfn).isFreeHead(order) ||
          frame(pfn).prev() != prev || !blocks[order]) {
        panic("PAGE invalid buddy list", pfn, order);
      }
      --blocks[order];
      prev = pfn;
    }
    if (blocks[order]) {
      panic("PAGE incomplete buddy list", order, blocks[order]);
    }
  }
  if (free != freeCount) {
    panic("PAGE buddy zone count", free, freeCount);
  }
  return published;
}

namespace mmtest {
static void page_frame_test() {
  mm::PageFrame frame;
  frame.reset(mm::PageState::Stack);
  frame.setPrev(mm::PageFrame::PfnMask);
  frame.setNext(0xabcdeu);
  if (frame.state() != mm::PageState::Stack || frame.isHead() ||
      frame.prev() != mm::PageFrame::PfnMask || frame.next() != 0xabcdeu) {
    panic("PAGE frame state and links", frame.prev(), frame.next());
  }
  frame.reset(mm::PageState::Free);
  frame.setFreeHead(mm::BuddyZone::MaxOrder);
  frame.setPrev(0x54321u);
  frame.setNext(mm::PageFrame::PfnMask);
  if (!frame.isFreeHead(mm::BuddyZone::MaxOrder) || frame.prev() != 0x54321u ||
      frame.next() != mm::PageFrame::PfnMask) {
    panic("PAGE frame order and links", frame.prev(), frame.next());
  }
  frame.reset(mm::PageState::Heap);
  frame.setHeapHead(mm::MaxContiguousAllocPages);
  if (frame.state() != mm::PageState::Heap || !frame.isHead() ||
      frame.heapPages() != mm::MaxContiguousAllocPages || frame.next()) {
    panic("PAGE frame heap count", frame.heapPages(), frame.next());
  }
  frame.reset(mm::PageState::Used);
  if (frame.state() != mm::PageState::Used || frame.isHead() || frame.order() ||
      frame.heapPages() || frame.prev() != mm::BuddyZone::NoPfn ||
      frame.next() != mm::BuddyZone::NoPfn) {
    panic("PAGE frame reset", frame.prev(), frame.next());
  }
}

static void buddy_contiguous_pages_test() {
  constexpr u32 base = 16, count = 16;
  mm::PageFrame frames[count];
  mm::BuddyZone zone{frames, base, base + count, 0, 0, {}};
  zone.addFreeRange(base, base + count);

  if (zone.allocateHeap(3) != base || zone.frame(base).heapPages() != 4 ||
      zone.freeCount != count - 4 || zone.check() != count ||
      zone.release(base, 4, mm::PageState::Kernel) ||
      zone.releaseHeap(base + 1) || zone.releaseHeap(base) != 4 ||
      !zone.frame(base).isFreeHead(4)) {
    panic("PAGE heap block ownership", zone.freeCount, zone.heads[4]);
  }
  if (zone.allocate(9, mm::PageState::Kernel) != base || zone.freeCount != 7 ||
      zone.check() != count || !zone.release(base, 9, mm::PageState::Kernel) ||
      !zone.frame(base).isFreeHead(4) || zone.freeCount != count) {
    panic("PAGE exact 9-page buddy run", zone.freeCount, zone.heads[4]);
  }

  auto fill_with_single_pages = [&] {
    for (u32 pfn = base; pfn < base + count; ++pfn) {
      if (zone.allocate(1, mm::PageState::Kernel) != pfn) {
        panic("PAGE single-page buddy test setup", pfn, zone.freeCount);
      }
    }
  };

  // Isolate the free span so an aligned block elsewhere cannot mask fallback.
  fill_with_single_pages();
  if (zone.release(base + 1, 2, mm::PageState::Kernel) || zone.freeCount ||
      !zone.release(base + 1, 1, mm::PageState::Kernel) ||
      !zone.release(base + 2, 1, mm::PageState::Kernel) || zone.heads[1] ||
      zone.allocateHeap(2) != base + 1 || zone.freeCount ||
      zone.releaseHeap(base + 1) != 2 ||
      zone.allocate(2, mm::PageState::Kernel) != base + 1 || zone.freeCount) {
    panic("PAGE unaligned 2-page buddy run", zone.freeCount, zone.heads[1]);
  }
  if (zone.release(base + 1, 1, mm::PageState::Kernel) ||
      zone.release(base + 2, 1, mm::PageState::Kernel) ||
      zone.release(base + 1, 3, mm::PageState::Kernel) || zone.freeCount ||
      !zone.release(base + 1, 2, mm::PageState::Kernel) ||
      !zone.release(base + 3, 1, mm::PageState::Kernel) ||
      !zone.release(base + 5, 1, mm::PageState::Kernel) ||
      zone.allocateHeap(4) || zone.freeCount != 4 ||
      zone.allocateHeap(3) != base + 1 || zone.freeCount != 1 ||
      zone.frame(base + 1).heapPages() != 3 || zone.check() != count ||
      zone.releaseHeap(base + 2) || zone.releaseHeap(base) ||
      zone.release(base + 1, 3, mm::PageState::Kernel) ||
      zone.releaseHeap(base + 1) != 3 || zone.releaseHeap(base + 1) ||
      zone.frame(base + 4).state() != mm::PageState::Kernel ||
      zone.freeCount != 4 ||
      zone.allocate(3, mm::PageState::Kernel) != base + 1 ||
      zone.allocate(1, mm::PageState::Kernel) != base + 5) {
    panic("PAGE exact heap run and release", zone.freeCount, zone.heads[1]);
  }
  if (zone.release(base + 1, 5, mm::PageState::Kernel) || zone.freeCount ||
      !zone.release(base + 1, 3, mm::PageState::Kernel) ||
      !zone.release(base + 4, 1, mm::PageState::Kernel) ||
      !zone.release(base + 5, 1, mm::PageState::Kernel) ||
      zone.allocate(4, mm::PageState::Kernel) != base + 1 ||
      zone.freeCount != 1 || !zone.frame(base + 5).isFreeHead(0) ||
      zone.check() != count || zone.allocate(2, mm::PageState::Kernel) ||
      !zone.release(base + 1, 4, mm::PageState::Kernel) ||
      !zone.release(base, 1, mm::PageState::Kernel)) {
    panic("PAGE cross-block buddy run", zone.freeCount, zone.heads[4]);
  }
  for (u32 pfn = base + 6; pfn < base + count; ++pfn) {
    if (!zone.release(pfn, 1, mm::PageState::Kernel)) {
      panic("PAGE contiguous buddy test cleanup", pfn, zone.freeCount);
    }
  }
  if (!zone.frame(base).isFreeHead(4) || zone.freeCount != count) {
    panic("PAGE buddy coalescing", zone.freeCount, zone.heads[4]);
  }

  // Merge with a buddy in the middle of a list, exercising both link updates.
  fill_with_single_pages();
  if (!zone.release(base, 1, mm::PageState::Kernel) ||
      !zone.release(base + 2, 1, mm::PageState::Kernel) ||
      !zone.release(base + 4, 1, mm::PageState::Kernel) ||
      !zone.release(base + 3, 1, mm::PageState::Kernel) ||
      zone.frame(base + 4).next() != base ||
      zone.frame(base).prev() != base + 4 ||
      !zone.frame(base + 2).isFreeHead(1) ||
      !zone.release(base + 1, 1, mm::PageState::Kernel)) {
    panic("PAGE buddy unlink and merge", zone.freeCount, zone.heads[4]);
  }
  for (u32 pfn = base + 5; pfn < base + count; ++pfn) {
    if (!zone.release(pfn, 1, mm::PageState::Kernel)) {
      panic("PAGE buddy unlink test cleanup", pfn, zone.freeCount);
    }
  }
  if (!zone.frame(base).isFreeHead(4) || zone.freeCount != count ||
      zone.check() != count) {
    panic("PAGE buddy unlink test accounting", zone.freeCount, zone.heads[4]);
  }
}

static void buddy_boundary_test() {
  constexpr u32 base = 16;
  mm::PageFrame frames[4];
  for (mm::PageFrame& frame : frames) {
    frame.reset(mm::PageState::Reserved);
  }
  mm::BuddyZone lower{frames, base, base + 1, 0, 0, {}};
  mm::BuddyZone upper{frames + 1, base + 1, base + 4, 0, 0, {}};
  lower.addFreeRange(base, base + 1);
  upper.addFreeRange(base + 1, base + 2);
  upper.addFreeRange(base + 3, base + 4);

  if (!lower.frame(base).isFreeHead(0) ||
      !upper.frame(base + 1).isFreeHead(0) ||
      upper.frame(base + 2).state() != mm::PageState::Reserved ||
      lower.allocate(2, mm::PageState::Kernel) ||
      upper.allocate(2, mm::PageState::Kernel) ||
      lower.release(base, 2, mm::PageState::Free) || lower.check() != 1 ||
      upper.check() != 2) {
    panic("PAGE buddy zone and hole isolation", lower.freeCount,
          upper.freeCount);
  }
}

void page_allocator_test(void) {
  const u32 before = free_pages;
  const mm::PageWatermark before_watermark = mm::page_watermark();
  const auto low_before = mm::page_pool_low(),
             high_before = mm::page_pool_high();
  for (u32 offset = 0; offset < metadata_pages; ++offset) {
    if (page_frames[metadata_pfn + offset].state() != mm::PageState::Reserved) {
      panic("PAGE metadata reservation", metadata_pfn, offset);
    }
  }
  for (u32 pfn = system_first; pfn < system_end; ++pfn) {
    if (page_frames[pfn].state() != mm::PageState::Reserved)
      panic("PAGE BIOS root reservation", pfn, system_end);
  }
  if (kpage_free(page_frames) || page_free(0x200000u) || kpage_alloc_contiguous(0) ||
      kpage_alloc_contiguous(mm::MaxContiguousAllocPages + 1) || free_pages != before) {
    panic("PAGE reserved page and invalid run validation", free_pages, before);
  }

  auto* a = static_cast<u32*>(kpage_alloc());
  auto* b = static_cast<u32*>(kpage_alloc());
  if (!a || !b || a == b || !page_aligned(virt_to_phys(a)) ||
      !page_aligned(virt_to_phys(b)) || free_pages + 2 != before) {
    panic("PAGE one-page kernel allocation", virt_to_phys(a), virt_to_phys(b));
  }
  *a = 0x46454c49;
  *b = 0x58333221;
  if (*a != 0x46454c49 || *b != 0x58333221 || page_free(virt_to_phys(a)) ||
      !kpage_free(a) || !kpage_free(b) || kpage_free(a) ||
      free_pages != before) {
    panic("PAGE kernel page validation", free_pages, before);
  }

  const phys_t user = page_alloc();
  if (!user || !page_aligned(user) || user < BOOT_POOL_START ||
      (high.freeCount && user < direct_map_end) || free_pages + 1 != before ||
      kpage_free(reinterpret_cast<void*>(user)) || !page_free(user) ||
      page_free(user) || free_pages != before) {
    panic("PAGE user page validation", user, free_pages);
  }

  auto* page_base = static_cast<u8*>(kpage_alloc_contiguous(2));
  if (!page_base || !page_aligned(virt_to_phys(page_base)) || free_pages + 2 != before) {
    panic("PAGE two-page allocation", virt_to_phys(page_base), free_pages);
  }
  for (u32 i = 0; i < 2 * PAGE_SIZE; ++i) {
    if (page_base[i]) {
      panic("PAGE run zeroing", virt_to_phys(page_base), i);
    }
  }
  page_base[PAGE_SIZE] = 1;
  if (kpage_free(page_base) || kpage_free(page_base + PAGE_SIZE) ||
      kpage_free_contiguous(page_base, 3) || page_base[PAGE_SIZE] != 1 ||
      free_pages + 2 != before) {
    panic("PAGE contiguous allocation boundary", virt_to_phys(page_base), free_pages);
  }
  if (!kpage_free_contiguous(page_base, 2) || kpage_free_contiguous(page_base, 2)) {
    panic("PAGE two-page release", virt_to_phys(page_base), free_pages);
  }

  page_frame_test();
  buddy_contiguous_pages_test();
  buddy_boundary_test();
  const u32 checked_low = low.check(), checked_high = high.check();
  if (checked_low != low.publishedCount ||
      checked_high != high.publishedCount ||
      checked_low + checked_high != published_pages ||
      low.freeCount + high.freeCount != free_pages ||
      low_before.free != low.freeCount || high_before.free != high.freeCount ||
      low_before.watermark != mm::page_watermark_low() ||
      high_before.watermark != mm::page_watermark_high() ||
      free_pages != before || mm::page_watermark() != before_watermark) {
    panic("PAGE allocator totals", checked_low + checked_high, free_pages);
  }
  pr_debug("PAGE allocator self-check passed\n");
}

#ifdef PAVONIS_SHELL_BRIDGE
static bool valid_test_watermarks(u32 criticalBelow, u32 normalAbove) {
  return normalAbove <= PHYS_LIMIT_PAGES && criticalBelow <= normalAbove;
}

bool overrideWatermarks(u32 criticalBelow, u32 normalAbove, const u32* owner) {
  if (!valid_test_watermarks(criticalBelow, normalAbove)) {
    return false;
  }
  test_watermarks = {criticalBelow, normalAbove};
  test_watermarks_owner = owner;
  test_watermarks_active = true;
  return true;
}

void restoreWatermarks(const u32* owner) {
  if (!owner || owner == test_watermarks_owner) {
    test_watermarks_active = false;
    test_watermarks_owner = nullptr;
  }
}

bool overridePoolWatermarks(u32 critLow, u32 normLow, u32 critHigh,
                            u32 normHigh) {
  if (!valid_test_watermarks(critLow, normLow) ||
      !valid_test_watermarks(critHigh, normHigh)) {
    return false;
  }
  test_low_watermarks = {critLow, normLow};
  test_high_watermarks = {critHigh, normHigh};
  test_pool_watermarks_active = true;
  return true;
}

void restorePoolWatermarks() {
  test_pool_watermarks_active = false;
}

phys_t allocateFallbackPage() {
  return allocate_user_page(false);
}
#endif
}  // namespace mmtest
