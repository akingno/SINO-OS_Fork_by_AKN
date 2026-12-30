#pragma once
#include "../platform/include/sdk.h"

// Shell data must not become terminal commands. Keep the original bytes for
// files, pipes and the second sink of tee. Raw application writes stay raw.
static inline bool shell_control(u8 c) {
  return (c<32 && c!='\n' && c!='\t') || c==127;
}
static inline int shell_write(int handle,const void* data,u32 size,u32 type=0) {
  const auto* p=(const u8*)data;
  if (type && type!=STREAM_TERMINAL) return StreamWriteAll(handle,data,size);
  u32 first=0;
  while (first<size && !shell_control(p[first])) ++first;
  if (first==size) return StreamWriteAll(handle,data,size);
  if (!type) {
    StreamInfo info{};
    int rc=QueryStreamInfo(handle,&info);
    if (rc<0) return rc;
    if (info.type!=STREAM_TERMINAL) return StreamWriteAll(handle,data,size);
  }
  u8 clean[512];
  while (size) {
    u32 n=size>sizeof(clean) ? sizeof(clean) : size;
    for (u32 i=0;i<n;i++) clean[i]=shell_control(p[i]) ? '?' : p[i];
    int rc=StreamWriteAll(handle,clean,n);
    if (rc<0) return rc;
    p+=n; size-=n;
  }
  return S_OK;
}
