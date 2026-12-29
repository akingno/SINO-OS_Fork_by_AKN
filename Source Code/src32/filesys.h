#ifndef PAVONIS_FILESYS_H
#define PAVONIS_FILESYS_H
#include "object.h"
#include "vfs/vfs.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Policy is checked before dispatch. The caller's address space stays active. */
int filesys_pin_root(u32, u32, vfs::WorkingDirectory*&);
int filesys_chdir(vfs::WorkingDirectory*&, u32*, u32);
int filesys_call(Handle*, vfs::WorkingDirectory*, u32, u32, u32, u32, u32, u32, u32* user_pd);
int filesys_acquire_directory(Handle*, u32, u32);
void filesys_close(int);
int filesys_stream(Handle*, u32 file, u32 mode);
void filesys_stream_release(int);
int filesys_stream_io(Object*, bool reading, u32* pd, u32 address, u32 bytes);
int filesys_stream_info(Object*, StreamInfo&);
int filesys_stream_ready(Object*);
/* Trusted kernel entry; path is absolute in the mounted new namespace. */
int filesys_root_directory(Handle*, const char* path, u32 rights);
int filesys_image_node(Handle*, u32 directory, const char*, vfs::NodeRef&, vfs::WorkingDirectory*);
#ifdef __cplusplus
}
namespace mm { struct MaintenanceBudget; }
namespace vfs { class ReleaseFence; }
bool filesys_release_step(int pointer, u32& cursor, mm::MaintenanceBudget& budget, vfs::ReleaseFence** waiting = nullptr);
#endif
#endif
