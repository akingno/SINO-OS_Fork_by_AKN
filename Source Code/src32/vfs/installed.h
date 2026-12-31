#pragma once
#include "vfs.h"
#if PAVONIS_REMOTE
#include "../api.h"
#endif

namespace vfs::installed {
// Boot only. P2 stays noexec. Verify the complete remote catalog before use.
Status initialize(const MountRef& data);
bool ready();

#if PAVONIS_REMOTE
Status change(const InstallManifest&,Stage*);
Status record(InstallRecord&);
u32 index(const NodeRef&);
#endif
// The installer passes an exclusively owned unlinked P2 Stage and releases
// it on return. No service or startup authority is granted.
struct Approval {
  Name application;
  u64 bytes;
  u8 sha256[32];
};
#ifdef PAVONIS_SHELL_BRIDGE
Status publish_initial(const Approval&, Stage&);
Status probe(const char*);
#endif
}
