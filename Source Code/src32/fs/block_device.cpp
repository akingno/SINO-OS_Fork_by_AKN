#include "block_device.h"
#include "../disk.h"
#include "../mm/kmalloc.h"

namespace fs::block {
Status Volume::create(const Device& device, u64 start, u64 sectors, bool readonly,
                      VolumePurpose purpose, Volume& out) {
  if (!device.identity || !device.sectors || !sectors ||
      (purpose != VolumePurpose::Filesystem && purpose != VolumePurpose::Fixture)) {
    return Status::Invalid;
  }
  if (device.sector_bytes != 512 && !(device.sector_bytes == 2048 && device.readonly))
    return Status::NotSupported;
  if (sectors > (~0ull >> (device.sector_bytes == 512 ? 9 : 11)) || sectors > ~0ull - start)
    return Status::FileTooLarge;
  if (start >= device.sectors || sectors > device.sectors - start) return Status::Invalid;
  Volume result;
  result.device_ = device; result.start_ = start; result.sectors_ = sectors;
  result.bytes_ = sectors * device.sector_bytes;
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
    if (!device_.ops.write) { return Status::NotSupported; }
  } else if (!device_.ops.read) { return Status::NotSupported; }
  return Status::Ok;
}
namespace {
// Keep the optical scratch buffer off the ATA call path.
template<u32 Size>
__attribute__((noinline)) IoResult partial(const Device& device, u64 lba, u32 within, u8* out, u32 bytes) {
  u8 local[Size == 512 ? 512 : 1];
  u8* sector = Size == 512 ? local : static_cast<u8*>(kmalloc(Size));
  if (!sector) return {Status::NoMemory, 0};
  auto r = device.ops.read(device.context, lba, 1, sector);
  if (r.status == Status::Ok && r.bytes != Size) r.status = Status::Io;
  if (r.status == Status::Ok) {
    for (u32 i = 0; i < bytes; ++i) out[i] = sector[within + i];
  }
  if constexpr (Size != 512) kfree(sector);
  return {r.status, r.status == Status::Ok ? bytes : 0};
}
}
IoResult Volume::read(u64 offset, void* buffer, u32 bytes) const {
  Status status = preflight(offset, bytes, buffer, false);
  if (status != Status::Ok || !bytes) return {status, 0};
  const u32 size = sector_bytes(), shift = size == 512 ? 9 : 11;
  u32 done = 0;
  while (done < bytes) {
    u8* out = static_cast<u8*>(buffer) + done;
    u64 lba = start_ + ((offset + done) >> shift);
    u32 within = (u32)(offset + done) & (size - 1), left = bytes - done;
    u32 n = within || left < size ? (left < size - within ? left : size - within)
                                  : (left >> shift) << shift;
    auto r = n >= size ? device_.ops.read(device_.context, lba, n >> shift, out)
             : size == 512 ? partial<512>(device_, lba, within, out, n)
                           : partial<2048>(device_, lba, within, out, n);
    if (r.bytes > n) return {Status::Io, done};
    done += r.bytes;
    if (r.status != Status::Ok) return {r.status, done};
    if (r.bytes != n) return {Status::Io, done};
  }
  return {Status::Ok, done};
}
IoResult Volume::write(u64 offset, const void* buffer, u32 bytes) const {
  Status status = preflight(offset, bytes, buffer, true);
  if (status != Status::Ok || !bytes) return {status, 0};
  return device_.ops.write(device_.context, start_ + offset / ata::SectorBytes,
                           bytes / ata::SectorBytes, static_cast<const u8*>(buffer));
}
Status Volume::flush() const {
  if (!valid()) { return Status::Invalid; }
  if (readonly_) { return Status::ReadOnly; }
  if (!device_.ops.flush) { return Status::NotSupported; }
  return device_.ops.flush(device_.context);
}
namespace {
u32 ata_slot(void* context) { return (u32)(static_cast<Disk*>(context) - disks); }
IoResult ata_read(void* context, u64 lba, u32 count, u8* buffer) {
  u32 done = disk_read((int)ata_slot(context), lba, count, buffer);
  return {done == count ? Status::Ok : Status::Io, done * ata::SectorBytes};
}
IoResult ata_write(void* context, u64 lba, u32 count, const u8* buffer) {
  u32 done = disk_write((int)ata_slot(context), lba, count, buffer);
  return {done == count ? Status::Ok : Status::Io, done * ata::SectorBytes};
}
Status ata_flush(void* context) {
  return disk_flush((int)ata_slot(context)) ? Status::Ok : Status::Io;
}
}
Status ata_device(u32 slot, Device& out) {
  if (slot >= 4) { return Status::Invalid; }
  const Disk& disk = disks[slot];
  if (disk.unsupported_sector) return Status::UnsupportedSector;
  if (!disk.present || !disk.sectors) { return Status::NotFound; }
  u64 sectors = disk.sectors;
  out = {slot + 1ull, sectors, ata::SectorBytes, false, &disks[slot], {ata_read, ata_write, ata_flush}};
  return Status::Ok;
}
}
