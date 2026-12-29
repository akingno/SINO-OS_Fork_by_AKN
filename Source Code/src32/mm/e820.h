#ifndef PAVONIS_MM_E820_H
#define PAVONIS_MM_E820_H
#include "addr.h"
#include "layout.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct PACKED {
  u32 base, base_hi, length, length_hi, type, attributes;
} E820Entry;

typedef struct {
  u32 start_pfn, end_pfn, type;
} BootRange;

/**
  启动步骤 B6
  page_init() 中调用 read_boot_memory_map()， 其读BIOS 内存记录条数然后取记录，
  然后使用此函数 进行转化，然后知道哪些页可用
*/
static inline int e820_range(const E820Entry* e, BootRange* out) {
  if (!(e->attributes & 1) || e->base_hi || (!e->length_hi && !e->length)) {
    return 0;
  }
  unsigned long long top = static_cast<u64>(PHYS_LIMIT_PAGES) << PAGE_SHIFT;
  unsigned long long base = e->base;
  unsigned long long length =
      (static_cast<u64>(e->length_hi) << 32) | e->length;
  unsigned long long end = length >= top - base ? top : base + length;
  u32 start_pfn, end_pfn;
  if (e->type == 1) {
    start_pfn = static_cast<u32>((base + PAGE_OFFSET_MASK) >> PAGE_SHIFT);
    end_pfn = static_cast<u32>(end >> PAGE_SHIFT);
  } else {
    start_pfn = static_cast<u32>(base >> PAGE_SHIFT);
    end_pfn = static_cast<u32>((end + PAGE_OFFSET_MASK) >> PAGE_SHIFT);
  }
  if (start_pfn >= end_pfn)
    return 0;
  *out = BootRange{start_pfn, end_pfn, e->type};
  return 1;
}

/**
  find_boot_metadata() 中判断 e820_page_usable()
  用 e820_page_usable() 检查候选页，找出一段连续可用空间来存放 PageFrame 元数据，
  并把符合条件的页发布到 buddy 空闲链表。 之后进入正式映射建立环节
*/
static inline int e820_page_usable(const BootRange* ranges, u32 count,
                                   u32 pfn) {
  int usable = 0;
  for (u32 i = 0; i < count; i++) {
    const BootRange* r = &ranges[i];
    if (pfn < r->start_pfn || pfn >= r->end_pfn) {
      continue;
    }
    if (r->type != 1) {
      return 0;
    }
    usable = 1;
  }
  return usable;
}
#ifdef __cplusplus
}
#endif
#endif
