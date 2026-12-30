#pragma once

// Explicit files can be searched from EOF. A stream (including redirected
// stdin) must be consumed from its current position, without seeking.
namespace line_filters {
constexpr int QueueFull=4;
#ifdef PAVONIS_SHELL_BRIDGE
static u64 fileBytes;
static u32 queuePeak;
#endif

struct TailQueue {
  struct Block {
    Block* next;
    u32 end;
    u8 data[65504];
  };
  static constexpr u32 MaxBlocks=64;
  Block *first=nullptr, *last=nullptr;
  u32 begin=0, blocks=0, complete=0;
  void releaseFirst() {
    Block* old=first;
    first=old->next;
    if (!first) last=nullptr;
    free(old);
    --blocks;
    begin=0;
  }
  ~TailQueue() { while (first) releaseFirst(); }

  // Called only with a complete line in the queue. Each byte is scanned
  // at most once on eviction, even when a line spans several blocks.
  void discardLine() {
    --complete;
    for (;;) {
      bool found=first->data[begin++]=='\n';
      if (begin==first->end) {
        if (first==last) begin=last->end=0;
        else releaseFirst();
      }
      if (found) return;
    }
  }
  int append(const u8* data,u32 bytes,u32 lines) {
    for (u32 i=0;i<bytes;++i) {
      // Only a following byte starts another line. A final LF on its own
      // must not evict the oldest requested line.
      if (complete==lines) discardLine();
      if (!last || last->end==sizeof(last->data)) {
        if (blocks==MaxBlocks) return QueueFull;
        auto* block=static_cast<Block*>(malloc(sizeof(Block)));
        if (!block) return S_NOMEM;
        block->next=nullptr;
        block->end=0;
        if (last) last->next=block;
        else first=block;
        last=block;
        ++blocks;
#ifdef PAVONIS_SHELL_BRIDGE
        u32 allocated=sizeof(TailQueue)+blocks*sizeof(Block);
        if (allocated>queuePeak) queuePeak=allocated;
#endif
      }
      last->data[last->end++]=data[i];
      if (data[i]=='\n') ++complete;
    }
    return S_OK;
  }
};
static_assert(sizeof(TailQueue)+TailQueue::MaxBlocks*sizeof(TailQueue::Block)<=4*1024*1024,
              "tail queue includes block links and indices");

template<class Emit>
int streamTail(u32 input,u32 lines,Emit emit) {
  TailQueue queue;
  for (;;) {
    int n=StreamReadBlocking(input,file_commands::buffer,sizeof(file_commands::buffer),0);
    if (n<0) return n;
    if (!n) break;
    int rc=queue.append(file_commands::buffer,(u32)n,lines);
    if (rc!=S_OK) return rc;
  }
  while (queue.first) {
    int rc=emit(queue.first->data+queue.begin,queue.first->end-queue.begin);
    if (rc<0) return rc;
    queue.releaseFirst();
  }
  return S_OK;
}

template<class Emit>
int fileTail(int file,u64 length,u32 lines,Emit emit) {
  auto* data=file_commands::buffer;
  constexpr u32 capacity=sizeof(file_commands::buffer);
  auto readBlock=[&](u64 offset,u32 size) -> int {
    u32 done=0;
    while (done<size) {
      int n=FileReadAtV2(file,offset+done,data+done,size-done);
      if (n<=0) return n<0 ? n : S_CHANGED;
      done+=(u32)n;
#ifdef PAVONIS_SHELL_BRIDGE
      fileBytes+=(u32)n;
#endif
    }
    return S_OK;
  };
  u64 start=length;
  while (start && lines) {
    u32 size=start>capacity ? capacity : (u32)start;
    start-=size;
    int rc=readBlock(start,size);
    if (rc<0) return rc;
    // Skip exactly one trailing LF, even at a block boundary.
    if (start+size==length && data[size-1]=='\n') --size;
    while (size) {
      if (data[--size]=='\n' && !--lines) {
        start+=size+1;
        break;
      }
    }
  }
  while (start<length) {
    const u32 size=length-start>capacity ? capacity : (u32)(length-start);
    int rc=readBlock(start,size);
    if (rc<0) return rc;
    rc=emit(data,size);
    if (rc<0) return rc;
    start+=size;
  }
  return S_OK;
}
}
