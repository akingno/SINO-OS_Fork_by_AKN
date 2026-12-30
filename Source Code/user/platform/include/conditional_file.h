#pragma once
#include "sdk.h"
namespace pavonis::file_v2 {
// Single-use successor protocol for exclusive mkdir, nonempty writes,
// first publication and unlink. A failed step poisons the entire chain.
class Conditional : public NativeTransport {
  VolumeStamp expected{};
  bool active=false;
public:
  int begin(int directory) {
    int rc=api(SYS_FILE_CONDITION,directory,(u32)&expected,sizeof(expected));
    active=rc==S_OK;
    return rc;
  }
  u64 mount() const { return expected.mount; }
  int call(u32 operation,u32 handle,u32 arg,u32 bytes) {
    if (!active) { return S_CHANGED; }
    ConditionalFileRequest request{expected,operation,arg,bytes,0};
    int rc=api(SYS_FILE_CONDITION,handle,(u32)&request,sizeof(request));
    if (rc<0) { active=false; }
    else { ++expected.sequence; }
    return rc;
  }
};
}
