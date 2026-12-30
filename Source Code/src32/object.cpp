#include "klog.h"
#include "object.h"
#include "identifiers.h"
#include "task/wait.h"
#include "task/task.h"
#include "filesys.h"
#include "pipe.h"
#include "terminal.h"
#include "lib/kstring.h"
#include "panic.h"
#include "mm/maintenance.h"
#include "mm/page.h"
#include "mm/kmalloc.h"
#include "vfs/reclaim.h"
#include "sync/irq.h"
Object objects[OBJECTS];
extern "C" { ids::Stats identifier_stats; }
static ids::Cookies<HANDLES, ids::HandleCookieLimit> cookies;
#ifdef PAVONIS_SHELL_BRIDGE
static bool failSegmentAllocation;
#endif
static constexpr u32 ReservedHandle = 0x80000000u;
namespace {
struct CompletionStorage {};
}
void* operator new(decltype(sizeof(0)), void* storage, CompletionStorage) noexcept { return storage; }
namespace {
struct ReclaimCompletion {
  vfs::ReleaseFence fence;
  ObjectCleanup* owner = nullptr;
  ReclaimCompletion* next = nullptr;
  bool submitted = false, waiting = false;
};
ReclaimCompletion* completionHead;
ReclaimCompletion* completionTail;
void queueCompletion(ReclaimCompletion& item) {
  item.next = nullptr;
  if (completionTail) { completionTail->next = &item; } else { completionHead = &item; }
  completionTail = &item;
}
void wakeCompletion(void* context) {
  sync::IrqGuard guard;
  auto& item = *static_cast<ReclaimCompletion*>(context);
  if (!item.waiting) { panic("Duplicate completion wake", 0, 0); }
  item.waiting = false; queueCompletion(item);
}
struct ReleaseJob { bool active; u32 cursor, next; ObjectCleanup* owner; bool waiting; };
ReleaseJob jobs[OBJECTS];
u32 releaseHead, releaseTail;
ObjectCleanup* releaseOwner;
mm::MaintenanceBudget* releaseBudget;
bool servicing;
void completeOwner(ObjectCleanup* owner) {
  if (!owner) { return; }
  sync::IrqGuard guard;
  if (!owner->pending) { panic("Object cleanup ownership", 0, 0); }
  if (--owner->pending) { return; }
  auto resume = owner->resume;
  void* waiter = owner->waiter;
  owner->resume = nullptr; owner->waiter = nullptr;
  if (resume) { resume(waiter); }
}
void queueRelease(u32 slot) {
  jobs[slot].next = 0;
  if (releaseTail) { jobs[releaseTail - 1].next = slot + 1; } else { releaseHead = slot + 1; }
  releaseTail = slot + 1;
}
}
vfs::Status object_reserve_reclaim(ObjectCleanup* owner, vfs::ReleaseFence*& out) {
  if (out) { return vfs::Status::Invalid; }
  if (owner && owner->pending == ~0u) { return vfs::Status::Limit; }
  void* storage = kzalloc(sizeof(ReclaimCompletion));
  if (!storage) { return vfs::Status::NoMemory; }
  auto* item = new(storage, CompletionStorage{}) ReclaimCompletion{};
  item->owner = owner; if (owner) { ++owner->pending; }
  out = &item->fence; return vfs::Status::Ok;
}
void object_finish_reclaim(vfs::ReleaseFence* fence) {
  auto& item = *reinterpret_cast<ReclaimCompletion*>(fence);
  if (item.submitted) { panic("Duplicate completion transfer", 0, 0); }
  item.submitted = true; fence->seal();
  // No task: this is a fixed-size, allocation-free reservation unwind.
  if (!fence->inspect().pending) {
    completeOwner(item.owner);
    kfree(&item); return;
  }
  queueCompletion(item);
}
namespace {
void wakeRelease(void* context) {
  sync::IrqGuard guard;
  auto& job = *static_cast<ReleaseJob*>(context);
  // The active slot cannot be reused while its fence holds this registration.
  if (!job.active || !job.waiting) { panic("Object fence wake", 0, 0); }
  job.waiting = false; queueRelease((u32)(&job - jobs));
}
}
ObjectReleaseScope::ObjectReleaseScope(ObjectCleanup* owner, mm::MaintenanceBudget* budget)
  : previousOwner(releaseOwner), previousBudget(releaseBudget) { releaseOwner = owner; releaseBudget = budget; }
ObjectReleaseScope::~ObjectReleaseScope() { releaseOwner = previousOwner; releaseBudget = previousBudget; }
bool object_cleanup_work() { return releaseHead != 0 || completionHead; }
void object_cleanup_charge(mm::MaintenanceWork kind, u32 count) {
  if (releaseBudget && !releaseBudget->take(kind, count)) { panic("Object destructor budget", (u32)kind, count); }
}
void object_cleanup_step(mm::MaintenanceBudget& budget) {
  const bool previous = servicing; servicing = true;
  while (completionHead && budget.available(2)) {
    auto& item = *completionHead;
    completionHead = item.next; if (!completionHead) { completionTail = nullptr; }
    budget.take(mm::MaintenanceWork::Validate);
    const auto state = item.fence.inspect();
    if (state.pending) {
      item.waiting = true;
      if (!item.fence.wait(state.generation, wakeCompletion, &item)) {
        item.waiting = false; queueCompletion(item);
      }
      continue;
    }
    ObjectCleanup* owner = item.owner;
    budget.take(mm::MaintenanceWork::Unmap);
    const u32 low = mm::page_pool_low().free, high = mm::page_pool_high().free;
    kfree(&item);
    if (owner) {
      if (!owner->pending) { panic("Completion ownership", 0, 0); }
      owner->releasedLow += mm::page_pool_low().free - low;
      owner->releasedHigh += mm::page_pool_high().free - high;
      completeOwner(owner);
    }
  }
  while (releaseHead && budget.available(ObjectReleaseReserve)) {
    const u32 slot = releaseHead - 1;
    auto& job = jobs[slot]; auto& object = objects[slot];
    const u32 lowBefore = mm::page_pool_low().free, highBefore = mm::page_pool_high().free;
    ObjectReleaseScope scope(job.owner, &budget);
    bool done = true; vfs::ReleaseFence* waiting = nullptr;
    if (object.type == ObjType::DIRECTORY || object.type == ObjType::FILE || object.type == ObjType::STAGING) {
      done = filesys_release_step(object.value, job.cursor, budget, &waiting);
    } else {
      // Fixed-size payloads. RunData can release pending grants and pipe endpoints.
      budget.take(mm::MaintenanceWork::Validate);
      if (object.type == ObjType::PROCESS) { process_completion_release(object.value); }
      else if (object.type == ObjType::FILE_STREAM) { filesys_stream_release(object.value); }
      else if (object.type == ObjType::PIPE_READ || object.type == ObjType::PIPE_WRITE) { pipe_release(&object); }
      else if (object.type == ObjType::TERM_CONTROL || object.type == ObjType::TERM_CLIENT) { terminal::release(object); }
    }
    if (job.owner) {
      job.owner->releasedLow += mm::page_pool_low().free - lowBefore;
      job.owner->releasedHigh += mm::page_pool_high().free - highBefore;
    }
    releaseHead = job.next; if (!releaseHead) { releaseTail = 0; }
    if (!done) {
      if (waiting) {
        // Inspect/register use the fence generation: completion between them
        // cannot lose a wake. No callback can retain a completed/reused slot.
        sync::IrqGuard guard;
        job.waiting = true;
        if (!waiting->wait(waiting->inspect().generation, wakeRelease, &job)) {
          job.waiting = false; queueRelease(slot);
        }
        continue;
      }
      queueRelease(slot); break;
    }
    ObjectCleanup* owner = job.owner; job = {};
    completeOwner(owner);
  }
  servicing = previous;
}
int object_new(ObjType type, int value) {
  for (int i = 0; i < OBJECTS; i++) {
    if (!objects[i].refs && !jobs[i].active && objects[i].generation != 0xffffffffu) {
      // 每槽独立的完整 32 位代数；最后一代销毁后退役，不重新变成零。
      ids::Counter<0xffffffffu> counter{objects[i].generation};
      objects[i] = Object{counter.issue(), 1, type, value};
      identifier_stats.objects++;
      task::objectCreated((u32)i + 1);
      return i;
    }
  }
  identifier_stats.objectLimits++;
  return S_LIMIT;
}
Handle* HandleTable::lookup(u32 token, bool reserved) {
  const u32 slot = ids::handleSlot(token);
  if (!used.contains(slot)) { return nullptr; }
  Handle& item = segments[slot / SegmentSlots][slot % SegmentSlots];
  if (item.cookie != (token >> 8) || !!(item.rights & ReservedHandle) != reserved ||
      item.object >= OBJECTS) { return nullptr; }
  const Object& object = objects[item.object];
  return object.refs && object.generation == item.generation ? &item : nullptr;
}
u32 HandleTable::tokenAt(u32 slot) const {
  if (!used.contains(slot)) { return 0; }
  const Handle& item = segments[slot / SegmentSlots][slot % SegmentSlots];
  return item.rights & ReservedHandle ? 0 : ids::handleToken(slot, item.cookie);
}
u32 HandleTable::nextSlot(u32 start) const {
  while (start < HANDLES) {
    const u32 word = start / SegmentSlots;
    const u32 live = used.bits[word] & (~0u << (start % SegmentSlots));
    if (live) { return word * SegmentSlots + (u32)__builtin_ctz(live); }
    start = (word + 1) * SegmentSlots;
  }
  return HANDLES;
}
u32 HandleTable::rights(u32 token) {
  const Handle* item = lookup(token);
  return item ? item->rights : 0;
}
void HandleTable::release(u32 slot) {
  const u32 word = slot / SegmentSlots;
  used.remove(slot);
  if (!used.bits[word]) {
    kfree(segments[word]);
    segments[word] = nullptr;
  }
}

// Slab allocation does not switch tasks. Prepare storage before consuming
// the global cookie. No IRQ path issues handles or mutates these tables.
static int insertHandle(HandleTable& table, int index, u32 rights, bool reserved) {
  if (index < 0 || index >= OBJECTS || !objects[index].refs || (rights & ReservedHandle)) { return S_BADHANDLE; }
  int chosen = cookies.choose(table.used);
  if (chosen < 0) { ++identifier_stats.handleLimits; return S_LIMIT; }
  const u32 slot = (u32)chosen;
  Handle*& segment = table.segments[slot / HandleTable::SegmentSlots];
  if (!segment) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (failSegmentAllocation) { return S_NOMEM; }
#endif
    segment = static_cast<Handle*>(kmalloc(HandleTable::SegmentSlots * sizeof(Handle)));
    if (!segment) { return S_NOMEM; }
  }
  const u32 cookie = cookies.issue(slot);
  if (!cookie) { panic("Ineligible handle slot", slot, index); }
  segment[slot % HandleTable::SegmentSlots] =
      Handle{(u32)index, objects[index].generation, rights | (reserved ? ReservedHandle : 0u), cookie};
  table.used.add(slot);
  ++identifier_stats.handles;
  return (int)ids::handleToken(slot, cookie);
}
int handle_open(HandleTable& table, int index, u32 rights) {
  return insertHandle(table, index, rights, false);
}
int handle_reserve(HandleTable& table, int index, u32 rights) {
  return insertHandle(table, index, rights, true);
}
void handle_publish(HandleTable& table, u32 h) {
  Handle* item = table.lookup(h, true);
  if (!item) { panic("Handle reservation", h, 0); }
  item->rights &= ~ReservedHandle;
}
void handle_cancel(HandleTable& table, u32 h) {
  Handle* item = table.lookup(h, true);
  if (!item) { panic("Handle cancellation", h, 0); }
  const u32 slot = ids::handleSlot(h), index = item->object;
  if (cookies.retract(slot, item->cookie)) { --identifier_stats.handles; }
  table.release(slot);
  object_unref(index);
}
Object* handle_get(HandleTable& table, u32 h, ObjType type, u32 rights) {
  const Handle* item = table.lookup(h);
  if (!item || (item->rights & rights) != rights) { return nullptr; }
  Object* object = &objects[item->object];
  return object->type == type ? object : nullptr;
}
/* Drop either a handle reference or a kernel execution reference. */
void object_unref(int index) {
  if (index < 0 || index >= OBJECTS || !objects[index].refs) { return; }
  if (releaseBudget && !releaseBudget->take(mm::MaintenanceWork::Reference)) { panic("Object reference budget", index, 0); }
  Object* o = &objects[index];
  if (!--o->refs) {
    ObjectCleanup* owner = releaseOwner;
    if (!owner && (o->type == ObjType::DIRECTORY || o->type == ObjType::FILE || o->type == ObjType::STAGING ||
                   o->type == ObjType::FILE_STREAM)) {
      owner = task::objectCleanupOwner();
    }
    jobs[index] = {true, 0, 0, owner};
    if (owner) { ++owner->pending; }
    task::objectClosed((u32)index + 1);
    if (o->type == ObjType::DIRECTORY || o->type == ObjType::FILE || o->type == ObjType::STAGING) { filesys_close(o->value); }
    else if (o->type == ObjType::PIPE_READ || o->type == ObjType::PIPE_WRITE) { pipe_close(o); }
    else if (o->type == ObjType::TERM_CONTROL || o->type == ObjType::TERM_CLIENT) { terminal::close(*o); }
    queueRelease((u32)index);
    if (!releaseBudget && !servicing) {
      mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats);
      budget.turn(); object_cleanup_step(budget);
    }
  }
}
int handle_close(HandleTable& table, u32 h) {
  const Handle* item = table.lookup(h);
  if (!item) { return S_BADHANDLE; }
  const u32 index = item->object;
  table.release(ids::handleSlot(h));
  task::handleClosed(table, h, index + 1);
  object_unref(index);
  return S_OK;
}
int handle_duplicate(HandleTable& table, u32 h, u32 rights) {
  const Handle* item = table.lookup(h);
  if (!item || !rights || (rights & ~item->rights)) { return S_BADHANDLE; }
  const u32 index = item->object;
  int result = handle_open(table, index, rights);
  if (result >= 0) { ++objects[index].refs; }
  return result;
}
void handles_close(HandleTable& table) {
  for (u32 i = table.nextSlot(0); i < HANDLES; i = table.nextSlot(i + 1)) {
    const u32 token = table.tokenAt(i);
    if (!token || handle_close(table, token) != S_OK) { panic("Invalid handle at teardown", i, token); }
  }
}
#ifdef PAVONIS_SHELL_BRIDGE
static void identifierBoundaryTests() {
  // 启动、无用户对象时暂存元数据；从不回退已经发布给用户的编号。
  static Object saved[OBJECTS];
  for (const auto& object : objects) {
    if (object.refs) { panic("Identifier test needs empty objects", 0, 0); }
  }
  memcpy(saved, objects, sizeof(saved));
  static decltype(cookies) savedCookies;
  savedCookies = cookies;
  const auto savedStats = identifier_stats;
  HandleTable table{};
  // Restrict issuance to one slot to force interleaved reservations in
  // different tables without relying on the global balancing order.
  HandleTable peer{};
  for (auto& counter : cookies.counters) { counter.value = ids::HandleCookieLimit; }
  cookies.counters[0].value = 0;
  int left = object_new(ObjType::EVENT, 0);
  int right = object_new(ObjType::EVENT, 0);
  int a = handle_reserve(table, left, 1);
  int b = handle_reserve(peer, right, 1);
  if (a <= 0 || b <= 0 || a == b || table.lookup(a) || peer.lookup(b)) {
    panic("Cross-table reservation", a, b);
  }
  handle_publish(peer, b);
  handle_cancel(table, a);
  if (cookies.counters[0].value != 2 || !peer.lookup(b) || peer.lookup(a) || table.lookup(b)) {
    panic("Cross-table cancellation", a, b);
  }
#if HANDLES > 32
  // Force a failed expansion of a populated table, then retry the same slot.
  cookies.counters[32].value = 0;
  const auto issued = identifier_stats.handles;
  failSegmentAllocation = true;
  const int failed = handle_duplicate(peer, b, 1);
  failSegmentAllocation = false;
  if (failed != S_NOMEM || identifier_stats.handles != issued || cookies.counters[32].value ||
      objects[right].refs != 1 || !peer.lookup(b)) { panic("Handle allocation rollback", failed, b); }
  int retry = handle_duplicate(peer, b, 1);
  if (retry != (int)ids::handleToken(32, 1)) { panic("Handle segment retry", retry, b); }
#endif
  handles_close(peer);
  for (const auto* segment : peer.segments) {
    if (segment) { panic("Handle segment leak", a, b); }
  }
  for (auto& object : objects) { object.generation = 0xffffffffu; }
  objects[0].generation--;
  for (auto& counter : cookies.counters) { counter.value = 0x7fffffu; }
  cookies.counters[HANDLES - 1].value = cookies.last(HANDLES - 1) - 1;
  int object = object_new(ObjType::EVENT, 0);
  int handle = handle_open(table, object, 3);
  if (object != 0 || objects[0].generation != 0xffffffffu || handle <= 0 ||
      (u32)handle != ids::handleToken(HANDLES - 1, cookies.last(HANDLES - 1)) ||
      !handle_get(table, (u32)handle, ObjType::EVENT, 1) ||
      handle_duplicate(table, (u32)handle, 1) != S_LIMIT || objects[0].refs != 1 ||
      handle_close(table, (u32)handle) != S_OK ||
      handle_get(table, (u32)handle, ObjType::EVENT, 1) ||
      object_new(ObjType::EVENT, 0) != S_LIMIT) {
    panic("Identifier exhaustion", 0, 0);
  }
  objects[1].generation = 0;
  object = object_new(ObjType::EVENT, 1);
  if (object != 1 || handle_open(table, object, 1) != S_LIMIT || objects[1].refs != 1) {
    panic("Retired identifier slot", 0, 0);
  }
  object_unref(object);
  memcpy(objects, saved, sizeof(saved));
  cookies = savedCookies;
  identifier_stats = savedStats;
  // objectCreated 在下次创建时重新绑定空桶；测试从未登记等待者。
  pr_debug("IDENTIFIERS object/cookie exhaustion PASS\n");
}
#endif
void object_tests(void) {
  HandleTable t{};
  int o = object_new(ObjType::EVENT, 0), h = handle_open(t, o, 3);
  if (h < 0 || !handle_get(t, (u32)h, ObjType::EVENT, 1) ||
      handle_get(t, (u32)h, ObjType::WINDOW, 1) ||
      handle_get(t, (u32)h, ObjType::EVENT, 4) || handle_close(t, (u32)h) ||
      handle_get(t, (u32)h, ObjType::EVENT, 1) ||
      handle_close(t, (u32)h) != S_BADHANDLE)
    { panic("Handle validation", 0, 0); }
  int b = object_new(ObjType::EVENT, 1), k = handle_open(t, b, 1);
  if (k == h || handle_get(t, (u32)h, ObjType::EVENT, 1))
    { panic("Stale handle", 0, 0); }
  int duplicate = handle_duplicate(t, (u32)k, 1);
  if (duplicate < 0 || objects[b].refs != 2 ||
      handle_duplicate(t, (u32)k, 2) != S_BADHANDLE)
    { panic("Handle duplication rights", 0, 0); }
  handle_close(t, (u32)k);
  int newer = handle_duplicate(t, (u32)duplicate, 1);
  if (newer == k || handle_get(t, (u32)k, ObjType::EVENT, 1))
    { panic("Duplicated stale slot", 0, 0); }
  handles_close(t);
  if (objects[b].refs)
    { panic("Object reference release", 0, 0); }
  int pendingObject = object_new(ObjType::EVENT, 0);
  int pending = handle_reserve(t, pendingObject, 1);
  if (pending < 0 || handle_get(t, pending, ObjType::EVENT, 0) ||
      handle_duplicate(t, pending, 1) != S_BADHANDLE || handle_close(t, pending) != S_BADHANDLE)
    { panic("Unpublished handle visibility", pending, 0); }
  handle_publish(t, pending);
  if (!handle_get(t, pending, ObjType::EVENT, 1)) { panic("Published handle visibility", pending, 0); }
  handle_close(t, pending);
  pendingObject = object_new(ObjType::EVENT, 0); pending = handle_reserve(t, pendingObject, 1);
  if (pending < 0) { panic("Handle reservation retry", pending, 0); }
  handle_cancel(t, pending);
  if (objects[pendingObject].refs) { panic("Cancelled handle reference", pending, 0); }
  pendingObject = object_new(ObjType::EVENT, 0);
  int retry = handle_reserve(t, pendingObject, 1);
  if (retry != pending) { panic("Cancelled handle cookie", retry, pending); }
  handle_cancel(t, retry);
  pr_debug("OBJECT handles rights/stale/release PASS\n");
#ifdef PAVONIS_SHELL_BRIDGE
  identifierBoundaryTests();
#endif
}
