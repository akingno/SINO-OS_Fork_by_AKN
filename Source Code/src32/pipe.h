#ifndef PAVONIS_PIPE_H
#define PAVONIS_PIPE_H
#include "object.h"
#ifdef __cplusplus
extern "C" {
#endif
int pipe_create(HandleTable&, u32, PipePair*, const u32* pd = nullptr);
u32 pipe_write_minimum(const Object*, u32);
u32 pipe_space(const Object*);
void pipe_release(Object*);
void pipe_close(Object*);
u32 pipe_peer(const Object*);
int pipe_acquire(HandleTable&, u32, int);
int pipe_transfer(Object*, int, void*, u32);
u32 pipe_pending(const Object*);
int pipe_ready(Object*);
void pipe_limits(PipeLimits*);
#ifdef __cplusplus
}
#endif
#endif
