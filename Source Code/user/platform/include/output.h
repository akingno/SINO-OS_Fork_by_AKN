#pragma once
#include "sdk.h"

namespace pavonis {
// Storage and handle are borrowed. A sink returns a byte count or a negative
// status. On failure never replay a prefix that the sink already accepted.
struct Output {
  using Sink=int (*)(int,const void*,u32);
  int handle=0, error=0;
  u8* buffer=nullptr;
  u32 capacity=0, used=0, confirmed=0;
  Sink sink=nullptr;

  void bind(int h,u8* storage,u32 size,Sink send=nullptr) {
    handle=h; buffer=storage; capacity=storage ? size : 0;
    used=confirmed=0; error=0; sink=send;
  }
  int open(int h,u8* storage,u32 size) {
    StreamInfo info{};
    bind(h,storage,size);
    error=QueryStreamInfo(h,&info);
    if (!error && !(info.mode&STREAM_MODE_WRITE)) { error=S_DENIED; }
    if (info.type!=STREAM_FILE) { capacity=0; }
    return error;
  }
  int flush() {
    return flushWith([&](int h,const void* data,u32 n) {
      return sink ? sink(h,data,n) : StreamWriteBlocking(h,data,n,0);
    });
  }
  template<class Send> int flushWith(Send send) {
    while (!error && confirmed<used) {
      const u32 left=used-confirmed;
      const u32 n=left>STREAM_IO_MAX ? STREAM_IO_MAX : left;
      const int rc=send(handle,buffer+confirmed,n);
      if (rc<=0 || (u32)rc>n) { error=rc<0 ? rc : S_IO; }
      else confirmed+=(u32)rc;
    }
    if (!error) { used=confirmed=0; }
    return error;
  }
  int write(const void* data,u32 n) {
    if (error || !n) { return error; }
    if (!data) { return error=S_INVALID; }
    if (!capacity) {
      Output direct;
      direct.bind(handle,(u8*)data,n,sink);
      direct.used=n;
      return error=direct.flush();
    }
    auto p=(const u8*)data;
    while (n && !error) {
      const u32 take=n<capacity-used ? n : capacity-used;
      memcpy(buffer+used,p,take);
      used+=take; p+=take; n-=take;
      if (used==capacity) { flush(); }
    }
    return error;
  }
  int read(int input,void* data,u32 n) {
    if (error) { return error; }
    int rc=StreamRead(input,data,n);
    if (rc!=S_AGAIN) { return rc; }
    if (flush()<0) { return error; }
    return StreamReadBlocking(input,data,n,0);
  }
};
}
