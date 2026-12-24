#include "../../src32/identifiers.h"
#include <cstdio>
#include <cstdlib>
static void check(bool ok) { if (!ok) { std::abort(); } }
int main() {
  {
    ids::IdentityPool<8, 4, 3> pool{};
    for (u32 round = 1; round <= 3; round++) {
      u32 tokens[8]{};
      for (u32 i = 0; i < 8; i++) {
        check(pool.reserve() == (int)i);
        tokens[i] = pool.commit(i);
        check(tokens[i] == (round << 4 | (i + 1)) && pool.lookup(tokens[i]) == (int)i);
      }
      check(pool.reserve() == -1);
      for (u32 token : tokens) { check(pool.release(token) && !pool.release(token)); }
    }
    check(pool.reserve() == -1);
    std::puts("PASS identifiers.pid.capacity-reuse-and-retirement");
  }
  {
    ids::IdentityPool<8, 4, 1> pool{};
    for (u32 i = 0; i < 100; i++) {
      check(pool.reserve() == 0 && pool.lookup(17) == -1 && pool.abort(0) && !pool.abort(0));
    }
    check(pool.reserve() == 0 && pool.commit(0) == 17 && !pool.commit(0) && !pool.abort(0));
    check(pool.release(17) && pool.reserve() == 1);
    std::puts("PASS identifiers.pid.reservation-rollback-without-consumption");
  }
  {
    ids::IdentityPool<8, 4, 0x07ffffffu> pool{};
    check(pool.reserve() == 0);
    const u32 old = pool.commit(0);
    check(pool.release(old) && pool.reserve() == 0);
    const u32 next = pool.commit(0);
    const u32 invalid[] = {0u, 1u, 16u, old, next ^ 8u, next | 0x80000000u, 0xffffffffu};
    for (u32 bad : invalid) {
      check(pool.lookup(bad) == -1 && !pool.release(bad));
    }
    check(pool.lookup(next) == 0 && pool.release(next));
    pool.slots[7].generation.value = 0x07fffffeu;
    for (u32 i = 0; i < 7; i++) { pool.slots[i].state = ids::State::Retired; }
    check(pool.reserve() == 7 && pool.commit(7) == 0x7ffffff8u);
    check(pool.release(0x7ffffff8u) && pool.reserve() == -1);
    std::puts("PASS identifiers.pid.stale-malformed-and-positive-boundary");
  }
  {
    ids::Cookies<24, 2> cookies{};
    for (u32 round = 1; round <= 2; round++) {
      for (u32 i = 0; i < 24; i++) {
        check(cookies.choose(0x00ffffffu) == (int)i && cookies.issue(i) == round);
      }
    }
    check(cookies.choose(0x00ffffffu) == -1 && !cookies.issue(24) && !cookies.issue(0));
    std::puts("PASS identifiers.cookie.balanced-global-slot-and-retirement");
  }
  {
    ids::Cookies<24, 0x7fffffu> cookies{};
    check(cookies.choose(0) == -1);
    check(!cookies.retract(24, 1) && !cookies.retract(0, 0));
    check(cookies.issue(0) == 1 && cookies.issue(0) == 2);
    check(!cookies.retract(0, 1) && cookies.counters[0].value == 2);
    check(cookies.retract(0, 2) && cookies.issue(0) == 2);
    for (auto& c : cookies.counters) { c.value = 0x7fffffu; }
    cookies.counters[23].value--;
    check(cookies.choose(1) == -1 && cookies.choose(1u << 23) == 23);
    check(((cookies.issue(23) << 8) | 24) == 0x7fffff18u);
    check(cookies.choose(0x00ffffffu) == -1);
    std::puts("PASS identifiers.cookie.occupied-slots-and-positive-boundary");
  }
  {
    ids::Counter<0xffffffffu> object{0xfffffffeu};
    ids::IdentityPool<1024, 11, 0xfffffu> thread{};
    thread.slots[0].generation.value = 0xffffeu;
    int slot = thread.reserve(); check(slot == 0);
    check(thread.abort(slot) && thread.slots[0].generation.value == 0xffffeu);
    slot = thread.reserve(); const u32 tid = thread.commit(slot);
    check(tid == 0x7ffff801u && thread.lookup(tid) == 0);
    check(thread.release(tid) && thread.lookup(tid) == -1 && thread.reserve() == 1);
    for (auto& record : thread.slots) { record.state = ids::State::Retired; }
    thread.slots[1023].state = ids::State::Free;
    thread.slots[1023].generation.value = 0xffffeu;
    check(thread.reserve() == 1023);
    const u32 last = thread.commit(1023);
    check(last == 0x7ffffc00u && thread.lookup(last) == 1023);
    check(thread.release(last) && thread.reserve() == -1 && thread.lookup(last) == -1);
    check(object.issue() == 0xffffffffu && !object.available() && !object.issue());
    std::puts("PASS identifiers.object-tid.full-width-nonwrapping-counters");
  }
}
