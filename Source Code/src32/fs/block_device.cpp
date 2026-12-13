#include "block_device.h"
#include "../disk.h"

namespace fs::block {
Status Volume::create(const Device& device, u64 start, u64 sectors, bool readonly,
                      VolumePurpose purpose, Volume& out) {
  if (!device.identity || !device.sectors || !sectors ||
      (purpose != VolumePurpose::Filesystem && purpose != VolumePurpose::LegacySnapshot && purpose != VolumePurpose::Fixture)) {
    return Status::Invalid;
  }
  // The current single-sector PIO driver has no 4Kn/LBA48 support.
  if (device.sector_bytes != ata::SectorBytes) { return Status::NotSupported; }
  if (sectors > ~0ull / ata::SectorBytes || sectors > ~0ull - start) { return Status::FileTooLarge; }
  if (start >= device.sectors || sectors > device.sectors - start) { return Status::Invalid; }
  // Check the final sector BEFORE narrowing either endpoint to driver u32 LBA.
  if (start >= ata::Lba28Sectors || sectors > (u64)ata::Lba28Sectors - start) { return Status::Limit; }
  Volume result;
  result.device_ = device; result.start_ = start; result.sectors_ = sectors;
  result.bytes_ = sectors * ata::SectorBytes;
  result.readonly_ = readonly || device.readonly; result.purpose_ = purpose;
  out = result; return Status::Ok;
}
Status Volume::preflight(u64 offset, u32 bytes, const void* buffer, bool write) const {
  if (!valid()) { return Status::Invalid; }
  if (bytes > ~0ull - offset) { return Status::FileTooLarge; }
  if (offset > bytes_ || (u64)bytes > bytes_ - offset) { return Status::Invalid; }
  if (bytes > MaxTransferBytes) { return Status::Limit; }
  if (!bytes) { return Status::Ok; }
  if (!buffer) { return Status::Invalid; }
  if (write) {
    if (readonly_) { return Status::ReadOnly; }
    if ((offset & (ata::SectorBytes - 1)) || (bytes & (ata::SectorBytes - 1))) { return Status::Invalid; }
    if (!device_.ops.write_sector) { return Status::NotSupported; }
  } else if (!device_.ops.read_sector) { return Status::NotSupported; }
  return Status::Ok;
}
IoResult Volume::read(u64 offset, void* buffer, u32 bytes) const {
  Status status = preflight(offset, bytes, buffer, false);
  if (status != Status::Ok || !bytes) { return {status, 0}; }
  u8* destination = static_cast<u8*>(buffer);
  u8 sector[ata::SectorBytes];
  u32 done = 0;
  while (done < bytes) {
    u64 position = offset + done;
    u32 within = (u32)(position & (ata::SectorBytes - 1));
    u32 count = ata::SectorBytes - within;
    if (count > bytes - done) { count = bytes - done; }
    u8* target = within || count != ata::SectorBytes ? sector : destination + done;
    u64 lba = start_ + position / ata::SectorBytes;
    // Immutable view + full request preflight prove this conversion is exact.
    status = device_.ops.read_sector(device_.context, (u32)lba, target);
    if (status != Status::Ok) { return {status, done}; }
    if (target == sector) {
      for (u32 i = 0; i < count; ++i) { destination[done + i] = sector[within + i]; }
    }
    done += count;
  }
  return {Status::Ok, done};
}
IoResult Volume::write(u64 offset, const void* buffer, u32 bytes) const {
  Status status = preflight(offset, bytes, buffer, true);
  if (status != Status::Ok || !bytes) { return {status, 0}; }
  const u8* source = static_cast<const u8*>(buffer);
  for (u32 done = 0; done < bytes; done += ata::SectorBytes) {
    u64 lba = start_ + (offset + done) / ata::SectorBytes;
    status = device_.ops.write_sector(device_.context, (u32)lba, source + done);
    if (status != Status::Ok) { return {status, done}; }
  }
  return {Status::Ok, bytes};
}
Status Volume::flush() const {
  if (!valid()) { return Status::Invalid; }
  if (readonly_) { return Status::ReadOnly; }
  if (!device_.ops.flush) { return Status::NotSupported; }
  return device_.ops.flush(device_.context);
}
namespace {
u32 ata_slot(void* context) { return (u32)(static_cast<Disk*>(context) - disks); }
Status ata_read(void* context, u32 lba, u8* buffer) {
  u32 slot = ata_slot(context);
  return disk_read((int)slot, lba, buffer) ? Status::Ok : Status::Io;
}
Status ata_write(void* context, u32 lba, const u8* buffer) {
  u32 slot = ata_slot(context);
  return disk_write((int)slot, lba, buffer) ? Status::Ok : Status::Io;
}
Status ata_flush(void* context) {
  return disk_flush((int)ata_slot(context)) ? Status::Ok : Status::Io;
}
}
Status ata_device(u32 slot, Device& out) {
  if (slot >= 4) { return Status::Invalid; }
  const Disk& disk = disks[slot];
  if (!disk.present || !disk.sectors) { return Status::NotFound; }
  u64 sectors = disk.sectors;
  if (sectors > ata::Lba28Sectors) { sectors = ata::Lba28Sectors; }
  out = {slot + 1ull, sectors, ata::SectorBytes, false, &disks[slot], {ata_read, ata_write, ata_flush}};
  return Status::Ok;
}
}
