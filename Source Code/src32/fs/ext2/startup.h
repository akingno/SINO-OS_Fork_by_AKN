#ifndef PAVONIS_EXT2_STARTUP_H
#define PAVONIS_EXT2_STARTUP_H
#include "mount.h"
namespace fs::ext2 {
// Quiescent init-thread composition, before handles or programs are published.
// Storage, inventory contexts and this object outlive all consumers.
struct Startup {
  Filesystem system;
  MountRef system_mount;
  Mounted data;
  Status data_status = Status::NotFound;
};
// Invalid system volume is fatal to setup. Data failure leaves the readonly
// system /home/user fallback available and is reported separately in data_status.
Status prepare_startup(const block::Volume& readonly_system, const volume::Inventory&,
                       const volume::Policy&, volume::Claims&, Startup&);
// Boot rollback only, requires all consumer references already released.
Status release_startup(volume::Claims&, Startup&);
void initialize_startup();
#if PAVONIS_HP
bool finish_hp();
#endif
int workspace_status();
#if PAVONIS_REMOTE
u64 install_capacity();
#endif
u32 workspace_candidates();
bool system_node(const NodeStat&);
bool trusted_program(const NodeStat&, const char* absolute);
}
#endif
