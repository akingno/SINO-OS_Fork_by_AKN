#include "mount.h"
#include "../../klog.h"
extern "C" { volatile i32 ext2_boot_status = (i32)vfs::Status::NotFound; }
namespace fs::ext2 {
namespace {
#ifndef SINO_VFS_HOST
void hex64(u64 value) {
  char text[19] = "0x0000000000000000";
  for (u32 i = 0; i < 16; ++i) { text[17-i] = "0123456789abcdef"[(value >> (i*4)) & 15]; }
  pr_debug(text);
}
#endif
Status phase(Status status, const char* name) {
#ifndef SINO_VFS_HOST
  if (status != Status::Ok) { pr_debug("EXT2 failure phase="); pr_debug(name); pr_debug(" status="); pr_debug_hex((u32)status); pr_debug("\n"); }
#else
  (void)name;
#endif
  return status;
}
void skip_cb(void*, u32 slot, Status reason) {
#ifndef SINO_VFS_HOST
  pr_debug("EXT2 skipped slot="); pr_debug_hex(slot); pr_debug(" reason="); pr_debug_hex((u32)reason); pr_debug("\n");
#else
  (void)slot; (void)reason;
#endif
}
Status probe_cb(void*, const block::Volume& view, volume::ProbeInfo& info) {
  Status s = inspect(nullptr, view, info);
#ifndef SINO_VFS_HOST
  pr_debug("EXT2 probe device="); hex64(view.device_identity());
  pr_debug(" start="); hex64(view.start_sector());
  pr_debug(" status="); pr_debug_hex((u32)s); pr_debug("\n");
#endif
  return s;
}
}
Status mount(const volume::Inventory& inventory, const volume::Policy& policy, volume::Claims& claims, Mounted& out, const PathRef* covered) {
  if (out.mount.valid() || out.selected.claim || out.filesystem.groups || !policy.readonly) { return Status::Invalid; }
  volume::Selected selected;
  Status s = volume::select(inventory, {nullptr, probe_cb, skip_cb}, policy, claims, selected);
  if (s != Status::NotFound && s != Status::Busy) { phase(s, "select"); }
  if (s != Status::Ok) { return s; }
  s = phase(open(selected.view, out.filesystem), "parse");
  if (s == Status::Ok) { s = phase(register_backend(operations(), &out.filesystem, true, out.mount), "register"); }
  if (s == Status::Ok) { s = phase(covered ? attach_mount(out.mount, *covered) : attach_root(out.mount), "attach"); }
  if (s != Status::Ok) {
    if (out.mount.valid()) { unregister_backend(out.mount); }
    close(out.filesystem); claims.release(selected.claim); return s;
  }
  out.selected = selected; return Status::Ok;
}
#ifndef SINO_VFS_HOST
namespace {
Mounted boot;
Status boot_device(void*, u32 slot, block::Device& device) {
  Status s = block::ata_device(slot, device);
  if (s == Status::Ok) {
    pr_debug("EXT2 inspect slot="); pr_debug_hex(slot); pr_debug(" device="); hex64(device.identity);
    pr_debug(" sectors="); hex64(device.sectors); pr_debug("\n");
  }
  return s;
}
}
void initialize() {
  volume::Policy policy; policy.allow_raw = true;
#ifdef SINO_EXT2_UUID
  const char* uuid = SINO_EXT2_UUID;
  for (u32 i = 0; i < 16; ++i) {
    auto digit = [](char c) -> u8 { return (u8)(c <= '9' ? c - '0' : c - 'a' + 10); };
    policy.expected.bytes[i] = (u8)(digit(uuid[i * 2]) * 16 + digit(uuid[i * 2 + 1]));
  }
  policy.mode = volume::SelectionMode::MatchUuid;
#endif
  Status s = mount({nullptr, boot_device, volume::InventorySlots}, policy, volume::runtime_claims(), boot);
  ext2_boot_status = (i32)s;
  pr_debug("EXT2 mount status="); pr_debug_hex((u32)s); pr_debug("\n");
  if (s == Status::NotFound || s == Status::Busy) { pr_debug("EXT2 not found: no available filesystem\n"); }
  if (s != Status::Ok) { return; }
  auto& chosen = boot.selected;
  pr_debug("EXT2 readonly device="); hex64(chosen.view.device_identity());
  pr_debug(" start="); hex64(chosen.view.start_sector()); pr_debug(" sectors="); hex64(chosen.view.sector_count());
  pr_debug(" block="); pr_debug_hex(boot.filesystem.block_size); pr_debug(" uuid=");
  char uuid_text[37]{}; u32 at = 0;
  for (u32 i = 0; i < 16; ++i) {
    if (i == 4 || i == 6 || i == 8 || i == 10) { uuid_text[at++] = '-'; }
    u8 b = boot.filesystem.uuid.bytes[i]; uuid_text[at++] = "0123456789abcdef"[b >> 4]; uuid_text[at++] = "0123456789abcdef"[b & 15];
  }
  pr_debug(uuid_text);
  pr_debug("\n");
  if (!(boot.filesystem.state & 1) || (boot.filesystem.state & 2)) { pr_debug("EXT2 warning: unclean/error volume, readonly\n"); }
}
#endif
}
