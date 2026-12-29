#ifndef PAVONIS_TASK_WAIT_H
#define PAVONIS_TASK_WAIT_H
#include "../types.h"
namespace task {
enum class WaitReason : u32 {
  NONE = 0, PIPE_READ = 1, PIPE_WRITE, COMPLETION, TERM_READ,
  EVENT, JOIN, TERM_INPUT, TERM_WRITE, TERM_EDIT_ACK, CONSOLE, Count, ANY_CHILD // separate per-process buckets
};
struct WaitKey { u32 object, generation; WaitReason reason; };
// object 使用索引 + 1；JOIN 选择线程槽及完整 TID，其他原因选择 Object 及其代数。
// 两种键共用等待机制，不增加端点引用。
void childQueueCreated(u32 slot, u32 pid);
void objectCreated(u32 object);
void objectClosed(u32 object);
void notify(u32 object, WaitReason reason, bool all = false);
bool waitOccupied(WaitKey key);
bool pipeWritersQueued(u32 reader);
void handoff(WaitKey key);
}
#endif
