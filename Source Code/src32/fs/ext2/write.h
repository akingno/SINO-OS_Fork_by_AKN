#ifndef PAVONIS_EXT2_WRITE_H
#define PAVONIS_EXT2_WRITE_H
#include "ext2.h"
namespace fs::ext2::write {
enum class State : u32 { Clean, DirtyPending, Dirty, CleanPending, Faulted };
struct Session {
  State state = State::Clean;
  Status first_error = Status::Ok;
  u64 sequence = 0;
  u32 private_inodes = 0, unlinked_pins = 0, reclaim_tasks = 0, repair_records = 0;
  u8* superblock = nullptr;
};
// Storage is prepared before the first write; opening performs no mutation.
Status open(Filesystem&, Session&);
void close(Session&);
Status access(const Session&);
Status dirty(Filesystem&, Session&);
Status failed(Session&, Status);
CommitResult commit(Filesystem&, Session&);
u64 maximum_length(u32 block_size);
Status calendar_seconds(u32 year, u32 month, u32 day, u32 hour, u32 minute, u32 second, u32&);
Status start(Filesystem&);
void stop(Filesystem&);
Status guard(Filesystem&);
Status copy_inode(Filesystem&, u64, u8*, u32);
bool held_unlinked(Filesystem&, u64);
Status pin(Filesystem&, u64);
void unpin(Filesystem&, u64, ReclaimSink&);
MutationResult create(void*, u64, Name, NodeKind, CreatedNode&, BackendCallContext&);
MutationResult remove(void*, u64, Name, NodeKind, BackendCallContext&);
MutationResult rename(void*, u64, Name, u64, Name, BackendCallContext&);
WriteResult data(void*, u64, u64, const void*, u32, WriteIntent, BackendCallContext&);
MutationResult truncate(void*, u64, u64, BackendCallContext&);
Status stage(void*, u64, u64, const BackendStat&, CreatedNode&, BackendCallContext&);
PublishResult publish(void*, u64, Name, u64, BackendCallContext&);
CommitResult volume_commit(void*);
}
#endif
