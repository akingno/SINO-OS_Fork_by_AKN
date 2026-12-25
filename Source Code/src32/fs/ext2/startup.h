#ifndef SINO_EXT2_STARTUP_H
#define SINO_EXT2_STARTUP_H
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
#ifdef SINO_EXT2_CANDIDATE
void initialize_candidate();
int workspace_status();
bool system_node(const NodeRef&);
bool trusted_program(const NodeRef&, const char* absolute);
#endif
}
#endif
