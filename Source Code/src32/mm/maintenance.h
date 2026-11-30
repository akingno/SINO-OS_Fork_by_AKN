#ifndef SINO_MM_MAINTENANCE_H
#define SINO_MM_MAINTENANCE_H
#include "../types.h"
namespace mm {
enum class MaintenanceWork : u32 { Owner, Vma, Table, Pte, Copy, Reserve, Index, Validate, Rollback, Unmap, Reference, Count };
struct MaintenanceStats {
  u32 rounds, lastUnits, maxUnits, deferred;
  u32 last[(u32)MaintenanceWork::Count], total[(u32)MaintenanceWork::Count];
  u32 invalidated, lowTurns, highTurns, globalTurns;
  u32 legacyCommits, legacyPtes, legacyPages;
  u32 releasedLow, releasedHigh;
  u32 highWhileLow;
};
static_assert(sizeof(MaintenanceStats) == 144, "host maintenance inspection layout");
// Visits cost one unit; copying/zeroing a page costs 16. A turn borrows from
// this same round allowance. It never creates or refills a private quota.
struct MaintenanceBudget {
  static constexpr u32 Limit = 256, Turn = 64;
  u32 used, stop;
  MaintenanceStats* stats;
  void begin(MaintenanceStats& value) {
    used = 0; stop = Limit; stats = &value; ++value.rounds;
    for (auto& count : value.last) { count = 0; }
  }
  void turn() { stop = used + Turn < Limit ? used + Turn : Limit; }
  bool take(MaintenanceWork kind, u32 count = 1) {
    const u32 cost = kind == MaintenanceWork::Copy || kind == MaintenanceWork::Reserve ? 16 : 1;
    if (count > (stop - used) / cost) { ++stats->deferred; return false; }
    used += count * cost;
    stats->last[(u32)kind] += count; stats->total[(u32)kind] += count;
    return true;
  }
  bool available(u32 units = 1) const { return units <= stop - used; }
  void finish() {
    stats->lastUnits = used;
    if (used > stats->maxUnits) { stats->maxUnits = used; }
  }
};
}
extern "C" mm::MaintenanceStats memory_maintenance_stats;
namespace mm {
extern u32 legacyMaintenanceDepth;
// B2 replaces these existing atomic destructors. Their real PTE/page work is
// reported separately and must never be mistaken for budget-enforced work.
struct LegacyMaintenance {
  LegacyMaintenance() { ++legacyMaintenanceDepth; ++memory_maintenance_stats.legacyCommits; }
  ~LegacyMaintenance() { --legacyMaintenanceDepth; }
};
}
#endif
