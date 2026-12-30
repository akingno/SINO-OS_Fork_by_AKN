#pragma once
#include "../../../src32/api.h"

namespace system_stats {
struct MemoryKiB { u64 total, used, free; };

inline bool memory(const SystemSnapshot& s,MemoryKiB& out) {
  if (s.size!=sizeof(s) || s.version!=SYSTEM_SNAPSHOT_VERSION ||
      !s.page_bytes || s.page_bytes%1024 ||
      s.low_free>s.low_published || s.high_free>s.high_published) return false;
  const u64 kib=s.page_bytes/1024;
  const u64 total=((u64)s.low_published+s.high_published)*kib;
  const u64 availablePages=(u64)s.low_free+s.high_free;
  const u64 free=availablePages*kib;
  out={total,total-free,free};
  return true;
}
}
