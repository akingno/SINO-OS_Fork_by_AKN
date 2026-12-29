#include "mount.h"
#ifndef PAVONIS_VFS_HOST
#include "../../vfs/cached_read.h"
#endif
#include "../../klog.h"
extern "C" { volatile i32 ext2_boot_status = (i32)vfs::Status::NotFound; }
namespace fs::ext2 {
namespace {
#ifndef PAVONIS_VFS_HOST
void hex64(u64 value) {
  char text[19] = "0x0000000000000000";
  for (u32 i = 0; i < 16; ++i) { text[17-i] = "0123456789abcdef"[(value >> (i*4)) & 15]; }
  pr_debug(text);
}
#endif
Status phase(Status status, const char* name) {
#ifndef PAVONIS_VFS_HOST
  if (status != Status::Ok) { pr_debug("EXT2 failure phase="); pr_debug(name); pr_debug(" status="); pr_debug_hex((u32)status); pr_debug("\n"); }
#else
  (void)name;
#endif
  return status;
}
void skip_cb(void*, u32 slot, Status reason) {
#ifndef PAVONIS_VFS_HOST
  pr_debug("EXT2 skipped slot="); pr_debug_hex(slot); pr_debug(" reason="); pr_debug_hex((u32)reason); pr_debug("\n");
#else
  (void)slot; (void)reason;
#endif
}
Status probe_cb(void* context, const block::Volume& view, volume::ProbeInfo& info) {
  Status s = inspect(context, view, info);
#ifndef PAVONIS_VFS_HOST
  pr_debug("EXT2 probe device="); hex64(view.device_identity());
  pr_debug(" start="); hex64(view.start_sector());
  pr_debug(" status="); pr_debug_hex((u32)s); pr_debug("\n");
#endif
  return s;
}
}
Status mount(const volume::Inventory& inventory, const volume::Policy& policy, volume::Claims& claims, Mounted& out, const PathRef* covered, BootVolumes* boot) {
  if (out.mount.valid() || out.selected.claim || out.filesystem.groups) { return Status::Invalid; }
  volume::Selected selected;
  Status s = volume::select(inventory, {boot, probe_cb, skip_cb}, policy, claims, selected);
  if (s != Status::NotFound && s != Status::Busy) { phase(s, "select"); }
  if (s != Status::Ok) { return s; }
  s = phase(open(selected.view, out.filesystem, boot), "parse");
  CachedRead reader = nullptr;
  InvalidateFile invalidate = nullptr;
#ifndef PAVONIS_VFS_HOST
  if (!selected.view.readonly()) { reader = read_cached; invalidate = invalidate_file; }
#endif
  if (s == Status::Ok) {
    s = phase(register_backend(operations(), &out.filesystem, selected.view.readonly(), out.mount,
                               false, reader, invalidate), "register");
  }
  if (s == Status::Ok) { s = phase(covered ? attach_mount(out.mount, *covered) : attach_root(out.mount), "attach"); }
  if (s != Status::Ok) {
    if (out.mount.valid()) { unregister_backend(out.mount); }
    close(out.filesystem); claims.release(selected.claim); return s;
  }
  out.selected = selected; return Status::Ok;
}
}
