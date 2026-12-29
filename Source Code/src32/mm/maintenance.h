#ifndef PAVONIS_MM_MAINTENANCE_H
#define PAVONIS_MM_MAINTENANCE_H
#include "../types.h"
namespace mm {
enum class MaintenanceWork : u32 { Owner, Vma, Table, Pte, Copy, Reserve, Index, Validate, Rollback, Unmap, Reference, Count };
struct MaintenanceStats {
  u32 rounds, lastUnits, maxUnits, deferred;
  u32 last[static_cast<u32>(MaintenanceWork::Count)];
  u32 total[static_cast<u32>(MaintenanceWork::Count)];
  u32 invalidated, lowTurns, highTurns, globalTurns;
  u32 transactionsDone, cleanupRounds, destroyedPages;
  u32 releasedLow, releasedHigh;
  u32 highWhileLow;
  u32 gateBlocks, cleanupFinished, cleanupAborted, maxWorkStreak, workStreak;
};
static_assert(sizeof(MaintenanceStats) == 164, "host maintenance inspection layout");
// Visits cost one unit; copying/zeroing a page costs 16. Each batch shares
// 256 units across its lanes (normally 64 each). Normal ranges run charged to
// their initiating thread and cooperate between batches. Exit cleanup can repeat
// batches in a scheduler-side 5 ms window, yielding to ready service/device work.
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
    const u32 index = static_cast<u32>(kind);
    stats->last[index] += count;
    stats->total[index] += count;
    return true;
  }
  // One allocation-free AVL mutation is indivisible. Reserve its bounded O(height)
  // cost from the same global allowance, then yield this lane immediately.
  bool tree(u32 height) {
    const u32 units = 8 * height + 16;
    if (units > Limit - used) { ++stats->deferred; return false; }
    stop = used + units; take(MaintenanceWork::Index, units); stop = used; return true;
  }
  bool available(u32 units = 1) const { return units <= stop - used; }
  // Fixed-size owner selection is indivisible. Borrow from the round while
  // preserving the lane's remainder so explicit recovery can consume Exhausted.
  bool owners(u32 count) {
    if (count > Limit - used) { ++stats->deferred; return false; }
    stop = stop + count < Limit ? stop + count : Limit;
    return take(MaintenanceWork::Owner, count);
  }
  void finish() {
    stats->lastUnits = used;
    if (used > stats->maxUnits) { stats->maxUnits = used; }
    stats->workStreak = used ? stats->workStreak + 1 : 0;
    if (stats->workStreak > stats->maxWorkStreak) { stats->maxWorkStreak = stats->workStreak; }
  }
};
}
extern "C" mm::MaintenanceStats memory_maintenance_stats;
#endif
