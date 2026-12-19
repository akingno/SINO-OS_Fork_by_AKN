/*
 * 物理页管理。记录哪些物理页可分配、各页的归属，以及如何归还已分配的页。
 * 对外提供页分配和释放、页框元数据及页池水位查询。虚拟地址映射见 paging.h。
 */

#ifndef SINO_MM_PAGE_H
#define SINO_MM_PAGE_H
#include "../types.h"
#include "layout.h"
#ifdef __cplusplus
extern "C" {
#endif

void page_init(void);
int page_boot_usable(phys_t address);
void page_publish_extended(void);
void* kpage_alloc(void);
// 分配并清零恰好 count 张连续低端页，返回内核直映地址。
void* kpage_alloc_contiguous(u32 count);
int kpage_free(void* page);
// 归还整次内核页分配，page 和 count 必须与原始分配匹配。
int kpage_free_contiguous(void* page, u32 count);
/* Internal guard ownership transition; only paging may call these. */
int kpage_guard_claim(void* page);
void kpage_guard_release(void* page);
phys_t page_alloc(void);
int page_free(phys_t page);

extern u32 free_pages;
extern u32 phys_pfn_end;  // E820 可用区间中最大的 end_pfn，不含该 PFN。

#ifdef __cplusplus
}

namespace mm {
enum class PageState : u8 { Free, Used, Reserved, Kernel, Guarded, Heap };
inline constexpr u32 MaxContiguousAllocPages = 128;
inline constexpr u32 SlabCacheCount = 8;

struct PageFrame {
  static constexpr u32 PfnMask = PHYS_LIMIT_PAGES - 1;

  PageState state() const { return static_cast<PageState>((lo >> 20) & 7u); }
  u32 order() const { return (lo >> 23) & 15u; }
  bool isHead() const { return (lo & HeadBit) != 0; }
  bool isSlab() const { return (lo & SlabBit) != 0; }
  bool isUserTable() const { return (lo & TableBit) != 0; }
  bool isUserDirectory() const { return (lo & DirectoryBit) != 0; }
  void setPaging(bool directory) { lo |= directory ? DirectoryBit : TableBit; hi = 0; }
  void clearPaging() { lo &= ~(TableBit | DirectoryBit); hi = 0; }
  u32 pagingCount() const { return hi & 0x7ffu; }
  u32 pagingLow() const { return (hi >> 11) & 0x7ffu; }
  void setPagingCounts(u32 present, u32 low) { hi = present | (low << 11); }
  u32 slabCache() const { return (hi >> 20) & (SlabCacheCount - 1); }
  u32 heapPages() const { return (hi >> HeapCountShift) & HeapCountMask; }
  bool isFreeHead(u32 expected) const {
    return isHead() && state() == PageState::Free && order() == expected;
  }

  u32 prev() const { return lo & PfnMask; }
  u32 next() const { return hi & PfnMask; }
  void setPrev(u32 pfn) { lo = (lo & ~PfnMask) | pfn; }
  void setNext(u32 pfn) { hi = (hi & ~PfnMask) | pfn; }
  // Kernel/Guarded 页复用空闲链 prev 的位。首帧记录页数，其余帧为 0。
  u32 kernelPageCount() const { return lo & PfnMask; }
  void setKernelPageCount(u32 count) { lo = (lo & ~PfnMask) | count; }

  // 启动步骤 B7 触发 reset，只填 state，其他都清零。
  void reset(PageState state) {
    lo = static_cast<u32>(state) << 20;
    hi = 0;
  }
  void setState(PageState state) {
    lo = (lo & ~(7u << 20)) | (static_cast<u32>(state) << 20);
  }
  void setFreeHead(u32 order) { lo = HeadBit | (order << 23); }
  void setHeapHead(u32 pages) {
    lo |= HeadBit;
    hi = (hi & ~(HeapCountMask << HeapCountShift)) | (pages << HeapCountShift);
  }
  void setSlab(u32 cache) {
    lo |= SlabBit;
    hi = (hi & PfnMask) | (cache << 20);
  }

private:
  // lo: prev 或 kernel 页数[19:0], state[22:20], order[26:23], head[27], slab[28].
  // hi: next[19:0], slab cache index[22:20], heap head page count[30:23].
  static constexpr u32 HeadBit = 1u << 27;
  static constexpr u32 SlabBit = 1u << 28;
  static constexpr u32 TableBit = 1u << 29;
  static constexpr u32 DirectoryBit = 1u << 30;
  static constexpr u32 HeapCountShift = 23;
  static constexpr u32 HeapCountMask = 0xff;
  static_assert(MaxContiguousAllocPages <= HeapCountMask, "heap page count must fit in the frame");
  u32 lo, hi;
};

static_assert(sizeof(PageFrame) == 8 && PageFrame::PfnMask == 0xfffffu,
              "page metadata must fit the 20-bit PFN layout and boot budget");

// Slab-owned pages cannot be freed or guarded via the regular page API.
void* slab_page_alloc(u32 cache);
int slab_page_cache(const void* address);  // -1 unless contained in a live slab.
bool slab_page_free(void* base, u32 cache);

// Heap allocations own contiguous pages and must be freed by their original base.
void* heap_page_alloc(u32 pages);
bool heap_page_free(void* base);
// Paging overlays only live, single kernel allocations; PFN metadata stays 8 bytes.
struct PagingCounts { u32 present, low; };
void paging_page_claim(void* page, bool directory);
PagingCounts paging_page_counts(const void* page, bool directory = false);
void paging_page_change(void* page, int present, int low, bool directory = false);
void paging_page_release(void* page, bool directory = false);

enum class PageWatermark : u8 { Normal, Low, Critical };
struct PagePoolStats {
  u32 free, published;
  PageWatermark watermark;
};

// Global reclaim and migration use independent pressure signals.
PageWatermark page_watermark();
PageWatermark page_watermark_low();
PageWatermark page_watermark_high();
PagePoolStats page_pool_low();
PagePoolStats page_pool_high();

bool migrationHasHeadroom();
u32 highReleaseEpoch();
u32 lowReleaseEpoch();

}//end of mm namespace

namespace mmtest {
void page_allocator_test(void);
}
#endif
#endif
