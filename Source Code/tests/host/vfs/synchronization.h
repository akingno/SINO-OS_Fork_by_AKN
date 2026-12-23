#ifndef VFS_HOST_SYNCHRONIZATION_H
#define VFS_HOST_SYNCHRONIZATION_H
namespace host_sync {
using Entry = void (*)(void*);
int spawn(Entry, void*);
void run();
void yield();
void cancel(int);
bool finished(int);
void reset();
unsigned blocked();
}
#endif
