#ifndef PAVONIS_FS_EXT2_H
#define PAVONIS_FS_EXT2_H
#include "../../vfs/backend.h"
#include "../../vfs/volume.h"

namespace fs::ext2 {
using namespace vfs;
namespace write { struct Runtime; }
// The caller owns the context for the registered mount. Geometry is immutable;
// write state and negotiated large-file feature fields use the volume lock.
struct Group { u32 bitmap, inode_bitmap, table, reserved_end; };
struct Filesystem;
bool backup_group(const Filesystem&, u32);
struct Filesystem {
  block::Volume volume;
  Group* groups = nullptr;
  u32 blocks = 0, inodes = 0, block_size = 0, first = 0, per_group = 0;
  u32 inodes_per_group = 0, inode_size = 0, group_count = 0;
  u32 first_inode = 11;
  u32 compat = 0, incompat = 0, ro_compat = 0, revision = 0, creator = 0;
  u16 state = 0;
  volume::Uuid uuid{};
  write::Runtime* writer = nullptr;
  Filesystem() = default;
  Filesystem(const Filesystem&) = delete;
  Filesystem& operator=(const Filesystem&) = delete;
};
// Boot-only filter. The same policy is checked on probe and on final open.
struct BootVolumes {
  volume::Uuid system{};
  bool other_label = false;
};
Status inspect(void*, const block::Volume&, volume::ProbeInfo&);
Status open(const block::Volume&, Filesystem&, BootVolumes* boot = nullptr);
// Only after unregistering the backend; performs no I/O.
void close(Filesystem&);
const BackendOps& operations();
}
extern "C" { extern volatile u32 ext2_temporary_buffers, ext2_inode_pins; }
#endif
