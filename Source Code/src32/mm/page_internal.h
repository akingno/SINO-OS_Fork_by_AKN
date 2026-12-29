#ifndef PAVONIS_MM_PAGE_INTERNAL_H
#define PAVONIS_MM_PAGE_INTERNAL_H

#include "page.h"

namespace mm {
// Single cache-owned frame. Caller initializes all bytes before publication.
phys_t tryCacheFrame(bool highPool);
bool freeCacheFrame(phys_t page);
bool isLowUserPage(phys_t page);
phys_t allocMigrationPage();  // High only. The caller must overwrite the entire page.

struct BuddyZone {
  static constexpr u32 MaxOrder = 10;
  static constexpr u32 NoPfn = 0;

  PageFrame* frames;  // Metadata for start, not for PFN 0.
  u32 start, end; // 管理范围
  u32 freeCount; // 还能分配的页数
  u32 publishedCount; // 已正式纳入这个池的页总数，包含已分配出去的页
  u32 heads[MaxOrder + 1]; // 每个 order 的 PageFrame 一个链， 以1开头，只存链的开头

  bool contains(u32 pfn, u32 count) const {
    return pfn >= start && pfn < end && count <= end - pfn;
  }
  PageFrame& frame(u32 pfn) const { return frames[pfn - start]; }

  void addFreeRange(u32 first, u32 last);
  u32 allocate(u32 count, PageState state);
  u32 allocateHeap(u32 pages);
  u32 releaseHeap(u32 first);
  bool release(u32 first, u32 count, PageState state);
  u32 check() const;

private:
  void link(u32 pfn, u32 order);
  void unlink(u32 pfn, u32 order);
  void merge(u32 pfn, u32 order);
  void addBlocks(u32 first, u32 last);
  void markAllocated(u32 first, u32 count, PageState state);
  u32 takeAligned(u32 order);
  u32 takeExact(u32 count);
  u32 findContiguousFreePages(u32 count) const;
  void takeContiguousFreePages(u32 first, u32 last);
};
}
#endif
