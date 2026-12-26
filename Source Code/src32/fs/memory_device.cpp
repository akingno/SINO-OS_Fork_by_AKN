#include "memory_device.h"
#include "../boot-layout.h"
namespace fs::block {
static_assert(BOOT_SYSTEM_START_SECTOR >= BOOT_RESERVED_SECTORS &&
              BOOT_SYSTEM_START_SECTOR % 2 == 0 && BOOT_SYSTEM_SECTORS % 2 == 0 &&
              BOOT_SYSTEM_START_SECTOR + BOOT_SYSTEM_SECTORS == BOOT_SECTORS,
              "invalid boot ext2 region");
Status MemoryDevice::initialize(const void* bytes, u32 size, u64 identity, Device& out) {
  if (bytes_ || !bytes || !size || (size & 511) || !identity) { return Status::Invalid; }
  // Reject pointer wrap before any sector pointer arithmetic (also on i386).
  if ((unsigned long long)(size - 1) > (unsigned long long)(~(__UINTPTR_TYPE__)0 - (__UINTPTR_TYPE__)bytes)) { return Status::Invalid; }
  bytes_ = static_cast<const u8*>(bytes); size_ = size;
  out = {identity, size / 512, 512, true, this, {read_sector, nullptr, nullptr}};
  return Status::Ok;
}
IoResult MemoryDevice::read_sector(void* context, u64 lba, u32 count, u8* out) {
  if (!context || !out || !count || count > MaxTransferBytes / 512) return {Status::Invalid, 0};
  const auto& memory = *static_cast<const MemoryDevice*>(context);
  u32 sectors = memory.size_ / 512;
  if (!memory.bytes_ || lba >= sectors || count > sectors - lba) return {Status::Invalid, 0};
  const u8* source = memory.bytes_ + lba * 512;
  for (u32 i = 0; i < count * 512; ++i) out[i] = source[i];
  return {Status::Ok, count * 512};
}
Status boot_system_volume(const Device& device, Volume& out) {
  if (!device.readonly || device.sectors != BOOT_SECTORS) { return Status::Invalid; }
  return Volume::create(device, BOOT_SYSTEM_START_SECTOR, BOOT_SYSTEM_SECTORS,
                        true, VolumePurpose::Filesystem, out);
}
}
