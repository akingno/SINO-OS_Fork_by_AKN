#ifndef PAVONIS_OBJECT_H
#define PAVONIS_OBJECT_H
#include "api.h"
#include "identifiers.h"
#ifdef __cplusplus
extern "C" {
#endif
#define OBJECTS 1024
#define HANDLES 255
constexpr u32 ObjectReleaseReserve = 32;
enum class ObjType : u32 { EVENT = 1, WINDOW, /* 3 retired */ PROCESS = 4, /* 5 retired */
       DIRECTORY = 6, FILE, STAGING, PIPE_READ, PIPE_WRITE,
       TERM_CONTROL, TERM_CLIENT, FILE_STREAM };
typedef struct {
  u32 object, generation, rights, cookie;
} Handle;

static_assert(FS_AT_CWD == ids::HandleSentinel, "reserve the working directory token");
struct HandleTable {
  static constexpr u32 SegmentSlots = 32;
  ids::Occupancy<HANDLES> used;
  Handle* segments[ids::Occupancy<HANDLES>::Words];

  Handle* lookup(u32 token, bool reserved = false);
  u32 tokenAt(u32 slot) const;
  u32 nextSlot(u32 start) const;
  u32 rights(u32 token);
  void release(u32 slot);
};
static_assert(sizeof(Handle) == 16, "handle segment budget");
typedef struct {
  u32 generation, refs;
  ObjType type;
  int value;
} Object;
extern Object objects[OBJECTS];
int object_new(ObjType, int);
void object_unref(int);
int handle_open(HandleTable&, int, u32);
// Kernel-only reservation: invisible to get/duplicate/close until publication.
int handle_reserve(HandleTable&, int, u32);
void handle_publish(HandleTable&, u32);
void handle_cancel(HandleTable&, u32);
Object *handle_get(HandleTable&, u32, ObjType, u32);
int handle_duplicate(HandleTable&, u32, u32);
int handle_close(HandleTable&, u32);
void handles_close(HandleTable&);
void object_tests(void);
#ifdef __cplusplus
}
namespace mm { struct MaintenanceBudget; enum class MaintenanceWork : u32; }
struct ObjectCleanup {
  u32 pending, releasedLow, releasedHigh;
  // One parked process owns this record until its last object completes.
  void (*resume)(void*);
  void* waiter;
};
namespace vfs { class ReleaseFence; enum class Status : i32; }
vfs::Status object_reserve_reclaim(ObjectCleanup*, vfs::ReleaseFence*&);
void object_finish_reclaim(vfs::ReleaseFence*);
class ObjectReleaseScope {
  ObjectCleanup* previousOwner;
  mm::MaintenanceBudget* previousBudget;
public:
  ObjectReleaseScope(ObjectCleanup* owner, mm::MaintenanceBudget* budget);
  ~ObjectReleaseScope();
};
bool object_cleanup_work();
void object_cleanup_step(mm::MaintenanceBudget& budget);
void object_cleanup_charge(mm::MaintenanceWork kind, u32 count = 1);
#endif
#endif
