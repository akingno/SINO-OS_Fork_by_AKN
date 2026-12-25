#ifndef SINO_FILESYS_H
#define SINO_FILESYS_H
#include "object.h"
#ifdef SINO_EXT2_CANDIDATE
#include "vfs/vfs.h"
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* Policy is checked before dispatch. The caller's address space stays active. */
int filesys_call(Handle*, u32, u32, u32, u32, u32, u32* user_pd);
int filesys_acquire_directory(Handle*, u32, u32);
int filesys_boot_execute(Handle*);
int filesys_executable(Handle*, u32 directory, const char* relative, char* absolute);
void filesys_close(int);
int filesys_workspace(Handle*);
/* Trusted kernel entry; path is absolute in the mounted new namespace. */
int filesys_root_directory(Handle*, const char* path, u32 rights);
#ifdef SINO_EXT2_CANDIDATE
int filesys_image_node(Handle*, u32 directory, const char*, vfs::NodeRef&);
#endif
#ifdef __cplusplus
}
namespace mm { struct MaintenanceBudget; }
namespace vfs { class ReleaseFence; }
bool filesys_release_step(int pointer, u32& cursor, mm::MaintenanceBudget& budget, vfs::ReleaseFence** waiting = nullptr);
#endif
#endif
