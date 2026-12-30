/* Bounded byte pipes. Kernel operations never sleep or retain user buffers.
   One object per endpoint; Dup/launch references keep that endpoint alive. */
#include "pipe.h"
#include "task/task.h"
#include "lib/kstring.h"
#include "mm/kmalloc.h"
#include "mm/page.h"
#include "mm/maintenance.h"
#include "mm/addr.h"
#include "mm/test_fault.h"
static constexpr u32 MaxPipePages = (PIPE_MAX_BYTES + PAGE_SIZE - 1) / PAGE_SIZE;
// Validate the endpoint, unmap each data page, then release the metadata.
static_assert(MaxPipePages + 2 <= ObjectReleaseReserve);
typedef struct {
  u8* pages[MaxPipePages];
  u32 pageCount;
  u32 capacity, head, used, readers, writers, ends;
  u32 readerObject, writerObject, readerGeneration, writerGeneration;
} Pipe;
static_assert(sizeof(Pipe) <= 128);
static u32 pipe_count;
#ifdef PAVONIS_SHELL_BRIDGE
// Cumulative allocations and live data pages, sampled outside timed transfers.
extern "C" { u32 pipe_pages_allocated, pipe_pages_live; }
#endif
static void freeBuffer(Pipe* p) {
#ifdef PAVONIS_SHELL_BRIDGE
  pipe_pages_live -= p->pageCount;
#endif
  while (p->pageCount) kpage_free(p->pages[--p->pageCount]);
  kfree(p);
}
static void destroy(Pipe* p) {
  object_cleanup_charge(mm::MaintenanceWork::Unmap, p->pageCount + 1);
  freeBuffer(p);
  pipe_count--;
}
void pipe_close(Object* endpoint) {
  Pipe* p = (Pipe*)endpoint->value;
  if (endpoint->type == ObjType::PIPE_WRITE) p->writers = 0; else p->readers = 0;
  process_pipe_wake(endpoint);
}
void pipe_release(Object* endpoint) {
  Pipe* p = (Pipe*)endpoint->value;
  if (!--p->ends) destroy(p);
}
/* Both endpoints share the pipe address. S_AGAIN guarantees a live peer. */
u32 pipe_peer(const Object* endpoint) {
  ObjType type = endpoint->type == ObjType::PIPE_READ ? ObjType::PIPE_WRITE : ObjType::PIPE_READ;
  const Pipe* p = (const Pipe*)endpoint->value;
  const u32 peer = type == ObjType::PIPE_READ ? p->readerObject : p->writerObject;
  const u32 generation = type == ObjType::PIPE_READ ? p->readerGeneration : p->writerGeneration;
  if (peer && objects[peer - 1].refs && objects[peer - 1].generation == generation &&
      objects[peer - 1].type == type) {
    return peer;
  }
  return 0;
}
void pipe_limits(PipeLimits* out) {
  *out = (PipeLimits){sizeof(*out), 1, PIPE_COUNT, PIPE_MAX_BYTES, STREAM_IO_MAX,
                      STREAM_WAIT_MAX, 15, 0};
}
/* 管道元数据共享 slab 页。字节缓冲按整页分配，数量和容量由固定配额限制。 */
int pipe_create(HandleTable& owner, u32 capacity, PipePair* out, const u32* pd) {
  if (!capacity || capacity > PIPE_MAX_BYTES) return S_INVALID;
  if (pipe_count >= PIPE_COUNT) return S_LIMIT;
  auto* p = static_cast<Pipe*>(kzalloc(sizeof(Pipe)));
  if (!p) return S_NOMEM;
  (void)pd;
  while (p->pageCount * PAGE_SIZE < capacity) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (pd && mmtest::fail(pd, mmtest::Stage::PipePage)) {
      freeBuffer(p);
      return S_NOMEM;
    }
#endif
    auto* page = static_cast<u8*>(kpage_alloc());
    if (!page) { freeBuffer(p); return S_NOMEM; }
    p->pages[p->pageCount++] = page;
#ifdef PAVONIS_SHELL_BRIDGE
    ++pipe_pages_allocated;
    ++pipe_pages_live;
#endif
  }
  pipe_count++; p->capacity = capacity;
  int reader = object_new(ObjType::PIPE_READ, (int)p);
  if (reader < 0) { destroy(p); return reader; }
  p->readerObject = (u32)reader + 1; p->readerGeneration = objects[reader].generation;
  p->ends = 1; p->readers = 1;
  int writer = object_new(ObjType::PIPE_WRITE, (int)p);
  if (writer < 0) { object_unref(reader); return writer; }
  p->writerObject = (u32)writer + 1; p->writerGeneration = objects[writer].generation;
  p->ends = 2; p->writers = 1;
  int rh = handle_open(owner, reader, 1);
  if (rh < 0) { object_unref(reader); object_unref(writer); return rh; }
  int wh = handle_open(owner, writer, 2);
  if (wh < 0) { handle_close(owner, (u32)rh); object_unref(writer); return wh; }
  *out = (PipePair){(u32)rh, (u32)wh};
  return 0;
}
int pipe_acquire(HandleTable& owner, u32 handle, int writing) {
  Object* o = handle_get(owner, handle, writing ? ObjType::PIPE_WRITE : ObjType::PIPE_READ,
                         writing ? 2 : 1);
  if (!o) return S_BADHANDLE;
  o->refs++;
  return (int)(o - objects);
}
u32 pipe_pending(const Object* o) { return ((const Pipe*)o->value)->used; }
int pipe_ready(Object* o) {
  Pipe* p = (Pipe*)o->value;
  if (o->type == ObjType::PIPE_WRITE)
    return !p->readers ? STREAM_HANGUP : p->used < p->capacity ? STREAM_WRITABLE : 0;
  return (p->used || !p->writers ? STREAM_READABLE : 0) |
         (!p->writers ? STREAM_HANGUP | (!p->used ? STREAM_EOF : 0) : 0);
}
u32 pipe_space(const Object* o) {
  const auto* p = (const Pipe*)o->value;
  return p->capacity - p->used;
}
u32 pipe_write_minimum(const Object* o, u32 bytes) {
  const auto* p = (const Pipe*)o->value;
  return bytes <= PIPE_ATOMIC_BYTES && bytes <= p->capacity ? bytes : 1;
}
// Single CPU, non-preemptible kernel. No waits between admission and publication.
int pipe_transfer(Object* o, int reading, void* buffer, u32 size) {
  Pipe* p = (Pipe*)o->value;
  if (size > STREAM_IO_MAX) return S_INVALID;
  if (!size) return 0; /* Not a peer-state/EOF probe. */
  u32 count;
  if (reading) {
    count = p->used;
    if (!count) return p->writers ? S_AGAIN : 0;
  } else {
    if (!p->readers) return S_CLOSED;
    count = pipe_space(o);
    if (count < pipe_write_minimum(o, size)) return S_AGAIN;
  }
  if (count > size) count = size;
  u32 offset = reading ? p->head : (p->head + p->used) % p->capacity;
  u8* bytes = (u8*)buffer;
  for (u32 left = count; left;) {
    const u32 within = page_offset(offset);
    u32 n = PAGE_SIZE - within;
    if (n > p->capacity - offset) n = p->capacity - offset;
    if (n > left) n = left;
    u8* chunk = p->pages[offset >> PAGE_SHIFT] + within;
    if (reading) memcpy(bytes, chunk, n);
    else memcpy(chunk, bytes, n);
    left -= n;
    bytes += n;
    offset += n;
    if (offset == p->capacity) offset = 0;
  }
  if (reading) { p->head = offset; p->used -= count; }
  else p->used += count;
  return (int)count;
}
