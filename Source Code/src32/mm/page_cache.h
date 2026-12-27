#ifndef SINO_MM_PAGE_CACHE_H
#define SINO_MM_PAGE_CACHE_H
#include "../types.h"

namespace mm::cache {
struct File { u64 mount, key; };
struct Entry;
class Pin {
  Entry* entry_ = nullptr;
  friend class Store;
public:
  Pin() = default;
  Pin(const Pin&) = delete;
  Pin& operator=(const Pin&) = delete;
  phys_t page() const;
  bool release();
  ~Pin() { release(); }
};
enum class Probe : u8 { Hit, WouldBlock, Invalid };
struct PoolStats {
  u32 limit, resident, probation, protectedPages;
};
struct Stats {
  PoolStats low, high;
  u32 metadataLimit, metadataPages, files, stale, hits, misses, comparisons;
  u32 fileHeight, pageHeight;
};

void init();
Stats stats();
// Thread context on the non-preemptive UP kernel. The caller validates the
// file and holds its node lock across lookup, backend read and publication.
Probe try_get(File file, u64 index, Pin& out);
// Bytes must be resident kernel memory. Short final pages are zero padded.
bool publish(File file, u64 index, const void* bytes, u32 length);
void invalidate(File file);
// One unpinned page per call. Stale records are detached in O(log n).
bool evict(bool high);
bool clean_stale();
#ifdef SINO_SHELL_BRIDGE
u32 test(u32 id);
#endif
}
#endif
