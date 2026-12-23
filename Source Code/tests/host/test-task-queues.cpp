#include "../../src32/task/feedback.h"
#include <cstdio>
#include <cstdlib>

using namespace task;
struct Scheduled {
  QueueLink<Scheduled> schedLink; u32 readyLane; u64 queuedEpoch;
  QueueLink<Scheduled>& queueLink() { return schedLink; }
};
struct Node {
  QueueLink<Node> link;
  QueueLink<Node>& queueLink() { return link; }
};
static void check(bool ok) { if (!ok) { std::abort(); } }
int main() {
  {
    IntrusiveQueue<Node> a{}, b{};
    Node nodes[96]{};
    for (auto& n : nodes) { check(a.push(n) && !a.push(n) && !b.push(n)); }
    for (u32 i = 0; i < 96; i += 2) { check(a.erase(nodes[i]) && !a.erase(nodes[i])); }
    for (u32 i = 1; i < 96; i += 2) { check(a.pop() == &nodes[i]); }
    check(a.empty() && !a.pop() && !a.size());
    for (auto& n : nodes) { check(b.push(n)); }
    for (auto& n : nodes) { check(b.pop() == &n); }
    std::puts("PASS task.queues.fifo-ownership-and-revoke-96");
  }
  {
    TimerHeap<96> heap{};
    TimerNode nodes[97]{};
    for (u32 i = 0; i < 96; i++) { check(heap.insert(nodes[i], 1000 - i)); }
    check(!heap.insert(nodes[96], 1) && !heap.insert(nodes[0], 1));
    for (u32 i = 0; i < 96; i += 2) { check(heap.erase(nodes[i]) && !heap.erase(nodes[i])); }
    for (u32 i = 95; i < 96; i -= 2) { check(heap.pop() == &nodes[i]); }
    check(!heap.size() && !heap.pop());
    std::puts("PASS task.queues.timer-capacity-and-cancel-96");
  }
  {
    TimerHeap<96> heap{};
    TimerNode nodes[96]{};
    constexpr u32 start = 0xfffffff0u;
    for (u32 i = 0; i < 96; i++) { check(heap.insert(nodes[i], start + i / 3)); }
    for (u32 i = 0; i < 96; i++) {
      check(heap.due(start + i / 3) && heap.pop() == &nodes[i]);
    }
    check(!heap.due(0));
    std::puts("PASS task.queues.timer-wrap-and-fifo-ties");
  }
  {
    TimerHeap<128> heap{};
    TimerNode nodes[96]{};
    for (u32 round = 0; round < 20; round++) {
      for (u32 i = 0; i < 96; i++) { check(heap.insert(nodes[i], (i * 37) % 96)); }
      for (u32 i = 0; i < 96; i += 3) { check(heap.erase(nodes[i])); }
      for (u32 i = 0; i < 96; i += 3) { check(heap.insert(nodes[i], 200 + i)); }
      u32 previous = 0;
      while (auto* n = heap.pop()) {
        check(n->deadline >= previous && !n->slot);
        previous = n->deadline;
      }
      check(heap.size() == 0);
    }
    std::puts("PASS task.queues.timer-revoke-and-reinsert");
  }
  {
    Feedback state{}; u64 remaining=0;
    state.refresh(1,remaining,100); check(remaining==200 && state.level==0);
    check(!state.charge(70,remaining,true) && remaining==130);
    state.refresh(1,remaining,100); check(remaining==130);
    check(state.charge(130,remaining,true) && state.level==1);
    remaining=400; check(!state.charge(399,remaining,true));
    check(state.charge(1,remaining,true) && state.level==2);
    FeedbackQueue<Scheduled> queue{}; Scheduled n[5]{};
    check(queue.push(n[0],5,false,1) && queue.push(n[1],2,false,1));
    check(queue.push(n[2],1,false,1) && queue.push(n[3],0,false,1));
    check(queue.push(n[4],2,true,1));
    check(queue.pop(1)==&n[3] && queue.pop(1)==&n[2]);
    check(queue.pop(1)==&n[4] && queue.pop(1)==&n[1] && queue.pop(1)==&n[0]);
    check(queue.empty() && queue.size()==0);
    std::puts("PASS task.queues.feedback-order-and-accounting");
  }
  {
    FeedbackQueue<Scheduled> queue{}; Scheduled n[96]{};
    for(u32 i=0;i<96;++i) check(queue.push(n[i],2+i%4,false,1));
    // Boost changes no owner. Cancel and gate arbitrary nodes immediately.
    for(u32 i=0;i<96;i+=3) check(queue.erase(n[i]) && !queue.erase(n[i]));
    for(u32 i=0;i<96;i+=3) check(queue.push(n[i],2,false,2));
    u32 seen=0, old=0;
    while(auto* n=queue.pop(2)) { ++seen; if(n->queuedEpoch==1) ++old; }
    check(seen==96 && old==64 && queue.empty());
    Feedback state{}; u64 remaining=1; state.level=3; state.epoch=1;
    state.refresh(2,remaining,100); check(state.level==0 && remaining==200);
    for(u32 i=0;i<96;++i) check(queue.push(n[i],5,false,2));
    for(auto& item:n) check(queue.erase(item));
    check(queue.empty() && queue.size()==0);
    Scheduled stale{}, fresh{};
    check(queue.push(stale,5,false,1));
    bool served=false;
    for(u32 i=0;i<8 && !served;++i) {
      check(queue.push(fresh,2,false,2));
      auto* next=queue.pop(2); served=next==&stale;
      if(served) { check(queue.erase(fresh)); }
    }
    check(served && queue.empty());
    std::puts("PASS task.queues.feedback-boost-revoke-and-gate");
  }
}
