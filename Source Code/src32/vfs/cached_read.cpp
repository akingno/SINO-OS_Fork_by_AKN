#include "cached_read.h"
#include "../mm/page_cache.h"
#include "../mm/kmap.h"
#include "../lib/kstring.h"
#ifdef PAVONIS_SHELL_BRIDGE
#include "../kernel.h"
#include "../disk.h"
#include "../mm/kmalloc.h"
extern "C" u32 disk_io_counts[3], data_read_counts[4];
extern "C" u64 task_cycles_per_tick;
static vfs::FileIdentity benchmarkBypass;
#endif

namespace vfs {
namespace {
static_assert(PAGE_SIZE == 4096, "file cache page size");
struct FilePages {
  using Pin = mm::cache::Pin;
  mm::cache::File file;
  bool get(u64 index, Pin& pin) {
    return mm::cache::try_get(file, index, pin, true) == mm::cache::Probe::Hit;
  }
  void copy(Pin& pin, u32 within, void* dst, u32 n) {
    auto* src = static_cast<u8*>(kmap(pin.page()));
    memcpy(dst, src + within, n);
    kunmap(src);
    pin.record_read(within, n);
  }
  void put(u64 index, const u8* bytes, u32 length, u32 readEnd = 0) {
    mm::cache::publish(file, index, bytes, length, readEnd);
  }
  u8* scratch() { return mm::cache::try_scratch(); }
  void free_scratch(u8* bytes) { mm::cache::release_scratch(bytes); }
};
}

void invalidate_file(FileIdentity file) {
  mm::cache::invalidate({file.mount_id, file.object_key});
}

// NodeLocks excludes every content mutation across backend waits. The node
// reference pins this identity, including unlinked files and replaced stages.
IoResult read_cached(const BackendOps& ops, void* context, FileIdentity file, u64 size,
                        u64 offset, void* buffer, u32 bytes) {
#ifdef PAVONIS_SHELL_BRIDGE
  if (file == benchmarkBypass) { return ops.read_at(context, file.object_key, offset, buffer, bytes); }
#endif
  FilePages cache{{file.mount_id, file.object_key}};
  return detail::read_pages(cache, ops, context, file, size, offset, buffer, bytes);
}
#ifdef PAVONIS_SHELL_BRIDGE
#include "cached_read_test.inc"
#include "writable_read_test.inc"
#include "read_benchmark.inc"
#endif
}
