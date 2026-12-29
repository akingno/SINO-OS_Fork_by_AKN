#ifndef PAVONIS_TEST_REQUEST_RECLAIM_SUPPORT_H
#define PAVONIS_TEST_REQUEST_RECLAIM_SUPPORT_H
#include <new>
#include "../../../src32/vfs/reclaim.h"
#include "../../../src32/mm/kmalloc.h"
inline vfs::Status reserve_request_reclaim(void*, vfs::ReleaseFence*& out) {
  void* storage = kzalloc(sizeof(vfs::ReleaseFence));
  if (!storage) { return vfs::Status::NoMemory; }
  out = new(storage) vfs::ReleaseFence; return vfs::Status::Ok;
}
inline void finish_request_reclaim(void*, vfs::ReleaseFence* fence) {
  fence->seal(); assert(!fence->inspect().pending);
  fence->~ReleaseFence(); kfree(fence);
}
#endif
