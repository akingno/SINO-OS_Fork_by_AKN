#ifndef PAVONIS_FS_EXT2_MOUNT_H
#define PAVONIS_FS_EXT2_MOUNT_H
#include "ext2.h"
namespace fs::ext2 {
struct Mounted {
  Filesystem filesystem;
  vfs::MountRef mount;
  vfs::volume::Selected selected;
};
// Quiescent boot context, before namespace consumers are published.
// Empty target, optional covered directory (null means namespace root).
// Successful ownership lasts until boot shutdown; failure releases the claim.
Status mount(const volume::Inventory&, const volume::Policy&, volume::Claims&, Mounted&, const PathRef* covered = nullptr, BootVolumes* boot = nullptr);
}
extern "C" { extern volatile i32 ext2_boot_status; }
#endif
