#ifndef PAVONIS_FS_MEMORY_DEVICE_H
#define PAVONIS_FS_MEMORY_DEVICE_H
#include "block_device.h"
namespace fs::block {
// Borrowed immutable bytes: backing storage and this object must outlive all
// Device/Volume copies and filesystem references. Never enters ATA discovery.
class MemoryDevice {
  const u8* bytes_ = nullptr;
  u32 size_ = 0;
  static IoResult read_sector(void*, u64, u32, u8*);
public:
  MemoryDevice() = default;
  MemoryDevice(const MemoryDevice&) = delete;
  MemoryDevice& operator=(const MemoryDevice&) = delete;
  // Initialize once. Failure leaves both this object and out unchanged.
  Status initialize(const void*, u32 bytes, u64 identity, Device& out);
};
// The BIOS has copied only the ext2 system volume.
Status boot_system_volume(const Device&, Volume&);
}
#endif
