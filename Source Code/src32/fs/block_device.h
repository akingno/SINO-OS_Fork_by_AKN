#ifndef SINO_FS_BLOCK_DEVICE_H
#define SINO_FS_BLOCK_DEVICE_H
#include "../disk_limits.h"
#include "../vfs/vfs.h"

namespace fs::block {
using vfs::Status;
using vfs::IoResult;
constexpr u32 MaxTransferBytes = 65536;
constexpr u32 MaxReadSectors = MaxTransferBytes / ata::SectorBytes + 1;
constexpr u32 MaxWriteSectors = MaxTransferBytes / ata::SectorBytes;

// These callbacks transfer exactly one logical sector. A failed write may have
// reached the medium; callers must not treat confirmed bytes as rollback data.
struct DeviceOps {
  Status (*read_sector)(void*, u32 lba, u8*);
  Status (*write_sector)(void*, u32 lba, const u8*);
  Status (*flush)(void*);
};
struct Device {
  u64 identity = 0, sectors = 0;
  u32 sector_bytes = 0;
  bool readonly = false;
  void* context = nullptr;
  DeviceOps ops{};
};
enum class VolumePurpose : u32 { Filesystem = 1, LegacySnapshot = 2, Fixture = 3 };

// Copyable, immutable geometry/policy view, not an inode or ownership claim.
// Device callback context is borrowed and must outlive all copies and I/O.
class Volume {
  Device device_{};
  u64 start_ = 0, sectors_ = 0, bytes_ = 0;
  bool readonly_ = false;
  VolumePurpose purpose_ = VolumePurpose::Filesystem;
  Status preflight(u64 offset, u32 bytes, const void* buffer, bool write) const;
public:
  static Status create(const Device&, u64 start_sector, u64 sectors, bool readonly, VolumePurpose, Volume& out);
  bool valid() const { return device_.identity != 0; }
  u64 device_identity() const { return device_.identity; }
  u64 start_sector() const { return start_; }
  u64 sector_count() const { return sectors_; }
  u32 sector_bytes() const { return device_.sector_bytes; }
  u64 capacity_bytes() const { return bytes_; }
  bool readonly() const { return readonly_; }
  VolumePurpose purpose() const { return purpose_; }
  IoResult read(u64 offset, void* buffer, u32 bytes) const;
  IoResult write(u64 offset, const void* buffer, u32 bytes) const;
  Status flush() const;
};

// After disk_init, returns one boot-lifetime ATA slot identity and its currently
// addressable capacity. No probing/formatting/I/O is performed by this query.
Status ata_device(u32 slot, Device& out);
}
#endif
