#include "volume.h"

extern "C" { volatile u32 vfs_volume_claims = 0; }
namespace vfs::volume {
namespace {
Claims active_claims;
u32 little32(const u8* bytes) {
  return (u32)bytes[0] | ((u32)bytes[1] << 8) | ((u32)bytes[2] << 16) | ((u32)bytes[3] << 24);
}
bool zero(const u8* bytes, u32 count) {
  for (u32 i = 0; i < count; ++i) { if (bytes[i]) { return false; } } return true;
}
Status read(const Volume& view, u64 offset, void* data, u32 bytes) {
  IoResult result = view.read(offset, data, bytes);
  return result.status != Status::Ok ? result.status : result.bytes == bytes ? Status::Ok : Status::Io;
}
Status inspect(const Device& device, const Partition& partition, const Probe& probe, ProbeInfo& info) {
  Volume view;
  Status status = Volume::create(device, partition.start, partition.sectors, true, VolumePurpose::Filesystem, view);
  if (status != Status::Ok) { return status; }
  status = probe.inspect(probe.context, view, info);
  if (status != Status::Ok) { return status; }
  if (info.kind != FilesystemKind::Ext2 || !info.format_bytes || info.format_bytes > view.capacity_bytes() ||
      (info.format_bytes & (ata::SectorBytes - 1)) || (info.has_uuid && !valid_uuid(info.uuid))) { return Status::Corrupt; }
  return Status::Ok;
}
bool media_error(Status status) {
  return status == Status::Io || status == Status::Corrupt || status == Status::NotSupported;
}
Status get_ata(void*, u32 slot, Device& out) { return fs::block::ata_device(slot, out); }
}
Claims& runtime_claims() { return active_claims; }
Inventory ata_inventory() { return {nullptr, get_ata, InventorySlots}; }
Status discover(const Device& device, bool allow_raw, Layout& out) {
  Volume whole;
  Status status = Volume::create(device, 0, device.sectors, true, VolumePurpose::Filesystem, whole);
  if (status != Status::Ok) { return status; }
  u8 header[512], gpt[8]{};
  status = read(whole, 0, header, sizeof(header));
  if (status != Status::Ok) { return status; }
  if (device.sectors > 1) {
    status = read(whole, 512, gpt, sizeof(gpt));
    if (status != Status::Ok) { return status; }
    const char signature[] = "EFI PART"; bool match = true;
    for (u32 i = 0; i < 8; ++i) { if (gpt[i] != (u8)signature[i]) { match = false; } }
    if (match) { return Status::NotSupported; }
  }
  Layout result;
  if (header[510] != 0x55 || header[511] != 0xaa) {
    // Conservative raw admission: a damaged/nonempty partition table cannot
    // become a whole-device filesystem candidate merely by losing its magic.
    if (!zero(header + 446, 64) || header[510] == 0x55 || header[511] == 0xaa) { return Status::Corrupt; }
    if (!allow_raw) { return Status::NotSupported; }
    result.partitions[0] = {0, device.sectors, 0, 0}; result.count = 1;
    out = result; return Status::Ok;
  }
  result.kind = LayoutKind::Mbr;
  for (u32 i = 0; i < 4; ++i) {
    const u8* entry = header + 446 + i * 16;
    if (zero(entry, 16)) { continue; }
    u32 type = entry[4]; u64 start = little32(entry + 8), sectors = little32(entry + 12);
    if (type == 0xee || type == 5 || type == 0x0f || type == 0x85) { return Status::NotSupported; }
    if ((entry[0] != 0 && entry[0] != 0x80) || !type || !start || !sectors ||
        start >= device.sectors || sectors > device.sectors - start) { return Status::Corrupt; }
    Volume checked; status = Volume::create(device, start, sectors, true, VolumePurpose::Filesystem, checked);
    if (status != Status::Ok) { return status; }
    for (u32 n = 0; n < result.count; ++n) {
      const auto& previous = result.partitions[n];
      if (start < previous.start + previous.sectors && previous.start < start + sectors) { return Status::Corrupt; }
    }
    result.partitions[result.count++] = {start, sectors, i + 1, type};
  }
  if (!result.count) { return Status::Corrupt; }
  out = result; return Status::Ok;
}
Status Claims::check(const Volume& view) const {
  if (!view.valid()) { return Status::Invalid; }
  for (const auto& claim : claims_) {
    if (claim.token && claim.device == view.device_identity() &&
        claim.start < view.start_sector() + view.sector_count() && view.start_sector() < claim.start + claim.sectors &&
        (claim.purpose != view.purpose() || claim.writable || !view.readonly())) { return Status::Busy; }
  }
  return Status::Ok;
}
Status Claims::acquire(const Volume& view, u64& token) {
  if (token) { return Status::Invalid; }
  Status status = check(view); if (status != Status::Ok) { return status; }
  if (!next_) { return Status::Limit; }
  for (auto& claim : claims_) {
    if (!claim.token) {
      token = next_; next_ = next_ == ~0ull ? 0 : next_ + 1;
      ++vfs_volume_claims;
      claim = {token, view.device_identity(), view.start_sector(), view.sector_count(), view.purpose(), !view.readonly()};
      return Status::Ok;
    }
  }
  return Status::Limit;
}
Status Claims::release(u64& token) {
  if (!token) { return Status::Ok; }
  for (auto& claim : claims_) {
    if (claim.token == token) { claim = {}; token = 0; --vfs_volume_claims; return Status::Ok; }
  }
  return Status::NotFound;
}
bool valid_uuid(const Uuid& uuid) { return !zero(uuid.bytes, sizeof(uuid.bytes)); }
bool equal_uuid(const Uuid& a, const Uuid& b) {
  for (u32 i = 0; i < 16; ++i) { if (a.bytes[i] != b.bytes[i]) { return false; } } return true;
}
Status select(const Inventory& inventory, const Probe& probe, const Policy& policy, Claims& claims, Selected& out) {
  if (!inventory.get || !inventory.count || inventory.count > InventorySlots || out.claim || out.view.valid() ||
      (policy.mode != SelectionMode::UniqueValidFilesystem && policy.mode != SelectionMode::MatchUuid) ||
      (policy.mode == SelectionMode::MatchUuid && !valid_uuid(policy.expected))) { return Status::Invalid; }
  if (!probe.inspect) { return Status::NotSupported; }
  const bool by_uuid = policy.mode == SelectionMode::MatchUuid;
  Selected chosen;
  u32 matches = 0, ids = 0;
  bool blocked = false, examined = false;
  u64 device_ids[InventorySlots]{};
  auto skip = [&](u32 slot, Status reason) {
    if (probe.skipped) { probe.skipped(probe.context, slot, reason); }
    chosen.skipped |= 1u << slot;
    Status& recorded = chosen.skip_reason[slot];
    if (recorded == Status::Ok || recorded == Status::Busy || (recorded == Status::NotSupported && reason != Status::Busy)) { recorded = reason; }
  };
  for (u32 slot = 0; slot < inventory.count; ++slot) {
    Device device; Status status = inventory.get(inventory.context, slot, device);
    if (status == Status::NotFound) { continue; }
    if (status != Status::Ok) { return status; }
    for (u32 i = 0; i < ids; ++i) { if (device_ids[i] == device.identity) { return Status::Corrupt; } }
    device_ids[ids++] = device.identity;
    Layout layout; status = discover(device, true, layout);
    if (status != Status::Ok) {
      if (status != Status::NotSupported && !(by_uuid && media_error(status))) { return status; }
      skip(slot, status); continue;
    }
    for (u32 index = 0; index < layout.count; ++index) {
      const auto& partition = layout.partitions[index]; Volume view;
      status = Volume::create(device, partition.start, partition.sectors, policy.readonly, VolumePurpose::Filesystem, view);
      if (status != Status::Ok) { return status; }
      status = claims.check(view);
      if (status == Status::Busy) { blocked = true; skip(slot, status); continue; }
      if (status != Status::Ok) { return status; }
      if (layout.kind == LayoutKind::Raw && !policy.allow_raw) { skip(slot, Status::NotSupported); continue; }
      examined = true;
      ProbeInfo info; status = inspect(device, partition, probe, info);
      if (status == Status::NotFound) { continue; }
      if (status != Status::Ok) {
        if (!by_uuid || !media_error(status)) { return status; }
        skip(slot, status); continue;
      }
      if (by_uuid && (!info.has_uuid || !equal_uuid(info.uuid, policy.expected))) { continue; }
      ++matches; chosen.view = view; chosen.filesystem = info;
    }
  }
  if (matches > 1) { return Status::Exists; }
  if (!matches) {
    bool unsupported = false;
    for (Status reason : chosen.skip_reason) {
      if (reason == Status::Corrupt || reason == Status::Io) { return reason; }
      if (reason == Status::NotSupported) { unsupported = true; }
    }
    if (unsupported) { return Status::NotSupported; }
    return blocked && !examined ? Status::Busy : Status::NotFound;
  }
  Status status = claims.acquire(chosen.view, chosen.claim);
  if (status == Status::Ok) { out = chosen; } return status;
}
Status legacy_snapshot(Claims& claims, Volume& out, u64& token) {
  if (token) { return Status::Invalid; }
  Device device; Status status = fs::block::ata_device(LegacySlot, device);
  if (status != Status::Ok) { return status; }
  if (device.sectors < LegacyMinSectors) { return Status::NotFound; }
  Layout layout; status = discover(device, true, layout);
  if (status != Status::Ok) { return status; }
  const auto& partition = layout.partitions[0];
  if (layout.kind == LayoutKind::Mbr && (layout.count != 1 || partition.type != 0x7f || partition.start < 2048)) {
    return Status::NotSupported;
  }
  if (partition.sectors < LegacyMinSectors) { return Status::NotFound; }
  Volume view; status = Volume::create(device, partition.start, partition.sectors, false, VolumePurpose::LegacySnapshot, view);
  if (status != Status::Ok) { return status; }
  u64 claim = 0; status = claims.acquire(view, claim);
  if (status != Status::Ok) { return status; }
  u8 header[512], magic[2]{};
  status = read(view, 0, header, sizeof(header));
  if (status == Status::Ok) { status = read(view, 1024 + 56, magic, sizeof(magic)); }
  if (status == Status::Ok && magic[0] == 0x53 && magic[1] == 0xef) { status = Status::NotSupported; }
  if (status == Status::Ok) {
    const char signature[] = "SINODSK1"; bool known = true, blank = zero(header, sizeof(header));
    for (u32 i = 0; i < 8; ++i) { if (header[i] != (u8)signature[i]) { known = false; } }
    if (!known && (!blank || (layout.kind == LayoutKind::Raw && device.sectors > 65536))) { status = Status::NotSupported; }
  }
  if (status != Status::Ok) { claims.release(claim); return status; }
  out = view; token = claim; return Status::Ok;
}
}
