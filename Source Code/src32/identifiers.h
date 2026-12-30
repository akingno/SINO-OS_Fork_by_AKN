#ifndef PAVONIS_IDENTIFIERS_H
#define PAVONIS_IDENTIFIERS_H
#include "types.h"

// 单核、内核不可抢占；这些编号只由普通内核路径修改，不由 IRQ 分配。
namespace ids {
template<u32 Limit> struct Counter {
  u32 value;
  bool available() const { return value < Limit; }
  u32 issue() {
    if (!available()) { return 0; }
    return ++value;
  }
};

enum class State : u32 { Free, Reserved, Live, Retired };
template<u32 Count, u32 SlotBits, u32 Limit> struct IdentityPool {
  static_assert(Count < (1u << SlotBits), "slot zero is reserved");
  static_assert(Limit && Limit <= (0x7fffffffu >> SlotBits), "positive int tokens");
  struct Slot { Counter<Limit> generation; State state; } slots[Count];
  int reserve() {
    for (u32 i = 0; i < Count; i++) {
      if (slots[i].state != State::Free) { continue; }
      if (!slots[i].generation.available()) { slots[i].state = State::Retired; continue; }
      slots[i].state = State::Reserved;
      return (int)i;
    }
    return -1;
  }
  u32 commit(u32 slot) {
    if (slot >= Count || slots[slot].state != State::Reserved) { return 0; }
    u32 generation = slots[slot].generation.issue();
    if (!generation) { return 0; }
    slots[slot].state = State::Live;
    return (generation << SlotBits) | (slot + 1);
  }
  bool abort(u32 slot) {
    if (slot >= Count || slots[slot].state != State::Reserved) { return false; }
    slots[slot].state = State::Free;
    return true;
  }
  int lookup(u32 token) const {
    u32 slot = (token & ((1u << SlotBits) - 1)) - 1;
    if (!token || token > 0x7fffffffu || slot >= Count) { return -1; }
    const Slot& s = slots[slot];
    return s.state == State::Live && s.generation.value == (token >> SlotBits) ? (int)slot : -1;
  }
  bool release(u32 token) {
    int slot = lookup(token);
    if (slot < 0) { return false; }
    auto& s = slots[slot];
    s.state = s.generation.available() ? State::Free : State::Retired;
    return true;
  }
};

// cookie 按低字节槽号、跨所有句柄表分配。不能按进程重置，否则外来旧句柄可能别名。
// A table owns occupancy, while cookie issuance is shared across all tables.
inline constexpr u32 HandleSlotMask = 0xffu;
inline constexpr u32 HandleCookieLimit = 0x7fffffu;
inline constexpr u32 HandleSentinel = 0x7fffffffu;
constexpr u32 handleSlot(u32 value) { return (value & HandleSlotMask) - 1; }
constexpr u32 handleToken(u32 slot, u32 cookie) { return (cookie << 8) | (slot + 1); }

template<u32 Count> struct Occupancy {
  static constexpr u32 Words = (Count + 31) / 32;
  u32 bits[Words];
  bool contains(u32 slot) const {
    return slot < Count && (bits[slot / 32] & (1u << (slot % 32)));
  }
  void add(u32 slot) { bits[slot / 32] |= 1u << (slot % 32); }
  void remove(u32 slot) { bits[slot / 32] &= ~(1u << (slot % 32)); }
};

template<u32 Count, u32 Limit> struct Cookies {
  static_assert(Count && Count <= HandleSlotMask && Limit && Limit <= HandleCookieLimit,
                "positive handle encoding");
  Counter<Limit> counters[Count];
  static constexpr u32 last(u32 slot) {
    return handleToken(slot, Limit) == HandleSentinel ? Limit - 1 : Limit;
  }
  int choose(const Occupancy<Count>& used) const {
    int best = -1;
    for (u32 i = 0; i < Count; ++i) {
      if (used.contains(i) || counters[i].value >= last(i)) { continue; }
      if (best < 0 || counters[i].value < counters[best].value) { best = (int)i; }
    }
    return best;
  }
  u32 issue(u32 slot) {
    if (slot >= Count || counters[slot].value >= last(slot)) { return 0; }
    return counters[slot].issue();
  }
  // Only cancel an unpublished reservation; another table may have issued since.
  bool retract(u32 slot, u32 cookie) {
    if (slot >= Count || !cookie || counters[slot].value != cookie) { return false; }
    --counters[slot].value;
    return true;
  }
};

struct Stats {
  unsigned long long processes, abortedProcesses, objects, handles, threads;
  u32 processLimits, objectLimits, handleLimits, threadLimits;
  unsigned long long kernelThreads;
};
static_assert(sizeof(Stats) == 64, "read-only host observation layout");
}
extern "C" { extern ids::Stats identifier_stats; }
#endif
