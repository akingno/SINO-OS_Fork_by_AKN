#ifndef PAVONIS_TASK_FEEDBACK_H
#define PAVONIS_TASK_FEEDBACK_H
#include "collections.h"
namespace task {
enum class SchedulingClass : u8 { User, System, Kernel };
inline constexpr u32 UserLevels = 4, BoostTicks = 400;
inline constexpr u32 ServiceRanks = 2, ReadyRanks = ServiceRanks + UserLevels, ReadyLanes = ReadyRanks * 2;
static_assert(ReadyLanes <= 32, "ready lanes fit the bitmap");
inline constexpr u32 SliceTicks[UserLevels] = {2, 4, 8, 16};
struct Feedback {
  u64 epoch;
  u32 level;
  void refresh(u64 generation, u64& remaining, u64 unit) {
    if (epoch != generation) { epoch = generation; level = 0; remaining = unit * SliceTicks[0]; }
  }
  bool charge(u64 used, u64& remaining, bool user) {
    if (used < remaining) { remaining -= used; return false; }
    remaining = 0;
    if (user && level + 1 < UserLevels) { ++level; }
    return true;
  }
};
// Each node keeps its physical lane. Boosting never splices or moves queues.
// Only the twelve heads are inspected, irrespective of thread count.
template<class T> class FeedbackQueue {
  IntrusiveQueue<T> lanes_[ReadyLanes];
  u32 mask_, count_, turn_;
public:
  u32 size() const { return count_; }
  bool empty() const { return !mask_; }
  bool owns(const T& t) const { return t.readyLane < ReadyLanes && t.schedLink.owner == &lanes_[t.readyLane]; }
  bool push(T& t, u32 rank, bool priority, u64 epoch) {
    if (rank >= ReadyRanks || t.schedLink.linked()) { return false; }
    t.readyLane = rank * 2 + (priority ? 0 : 1); t.queuedEpoch = epoch;
    if (!lanes_[t.readyLane].push(t)) { return false; }
    mask_ |= 1u << t.readyLane; ++count_; return true;
  }
  bool erase(T& t) {
    if (!owns(t) || !lanes_[t.readyLane].erase(t)) { return false; }
    if (lanes_[t.readyLane].empty()) { mask_ &= ~(1u << t.readyLane); }
    --count_; return true;
  }
  u32 best(u64 epoch) const {
    u32 rank = ReadyRanks;
    for (u32 lane=0;lane<ReadyLanes;++lane) {
      if (!(mask_ & (1u<<lane))) { continue; }
      u32 value = lane/2;
      if (value>=2 && lanes_[lane].front()->queuedEpoch != epoch) { value=2; }
      if(value<rank) { rank=value; }
    }
    return rank;
  }
  T* peek(u64 epoch) const {
    const u32 rank=best(epoch);
    if(rank==ReadyRanks) { return nullptr; }
    if(rank<2) { return lanes_[rank*2].front() ? lanes_[rank*2].front() : lanes_[rank*2+1].front(); }
    // Old-generation heads alternate with the top-level queue. Within a
    // physical level, device/lock resumes keep priority over ordinary peers.
    for(u32 offset=0;offset<UserLevels;++offset) {
      const u32 level=(turn_+offset)%UserLevels+ServiceRanks;
      for(u32 kind=0;kind<2;++kind) {
        T* t=lanes_[level*2+kind].front();
        if(t && (t->queuedEpoch!=epoch ? 2u : level)==rank) { return t; }
      }
    }
    return nullptr;
  }
  T* pop(u64 epoch) {
    T* t=peek(epoch);
    if(t) { if(t->readyLane>=4) { turn_=(t->readyLane/2-ServiceRanks+1)%UserLevels; } erase(*t); }
    return t;
  }
};
}
#endif
