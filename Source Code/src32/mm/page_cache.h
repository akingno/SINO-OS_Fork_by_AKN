#ifndef PAVONIS_MM_PAGE_CACHE_H
#define PAVONIS_MM_PAGE_CACHE_H
#include "../types.h"
namespace mm { struct MaintenanceBudget; }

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
  void record_read(u32 within, u32 bytes);
  bool release();
  ~Pin() { release(); }
};
enum class Probe : u8 { Hit, WouldBlock, Invalid };
struct PoolStats {
  u32 limit, resident, probation, protectedPages;
  u32 reclaimable() const { return probation + protectedPages; }
  u32 held() const { return resident - reclaimable(); }
};
enum class Pressure : u8 { Low, High, Global };
enum class Progress : u8 { Empty, Pending, Released };
// At most one AVL mutation. Pending includes budget deferral and metadata
// consolidation that has not returned a frame in the requested zone yet.
Progress reclaim(Pressure target, MaintenanceBudget& budget);
bool reclaimable(Pressure target);
struct ReclaimStats {
  u32 turns, deferred, releasedLow, releasedHigh, metadata, admissions;
};
extern ReclaimStats reclaimed;
struct Stats {
  PoolStats low, high;
  u32 metadataLimit, metadataPages, files, stale, hits, misses, comparisons;
  u32 fileHeight, pageHeight;
};

void init();
Stats stats();
// Thread context on the non-preemptive UP kernel. The caller validates the
// file and holds its node lock across lookup, backend read and publication.
Probe try_get(File file, u64 index, Pin& out, bool deferPromotion = false);
// Bytes must be resident kernel memory. Short final pages are zero padded.
bool publish(File file, u64 index, const void* bytes, u32 length, u32 readEnd = 0);
void invalidate(File file);
// One unpinned page per call. Stale records are detached in O(log n).
bool evict(bool high);
bool clean_stale();
bool cleanup_pending();
void cleanup_step(MaintenanceBudget&);
// One optional low frame for edge reads, valid across backend waits.
u8* try_scratch();
void release_scratch(u8* page);
#ifdef PAVONIS_SHELL_BRIDGE
enum class Failure : u32 { None, Frame, Metadata };
extern Failure failure;
extern u32 bypasses;
u32 test(u32 id);
bool testWindow(u32 limit);
bool testFill(u32 count);
#endif
}
#endif
