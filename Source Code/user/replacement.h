#pragma once
#include "sdk.h"

namespace pavonis::replacement {
// A change token is meaningful only while the observed object is pinned.
// On success the caller owns the handle. Zero means the name was absent.
inline int observe(int root,const char* path,int& handle,FileStatV2& version) {
  version={};
  handle=OpenAtV2(root,path,FS_READ);
  if (handle==S_NOTFOUND) { handle=0; return S_OK; }
  if (handle<0) { return handle; }
  const int rc=FileGetStatV2(handle,&version);
  if (rc<0) { Close(handle); handle=0; }
  return rc;
}
inline int stage(int root,const char* path,int expected,const FileStatV2& version) {
  return FileStageV2(root,path,expected,version.change,expected?0:FILE_STAGE_EXPECT_ABSENT);
}
}
