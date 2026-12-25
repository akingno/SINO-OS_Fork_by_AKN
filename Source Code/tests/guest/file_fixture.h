#ifndef SINO_TEST_FILE_FIXTURE_H
#define SINO_TEST_FILE_FIXTURE_H
#include "sdk.h"
// Test fixture operations, not a public SDK or a kernel compatibility path.
// The candidate exclusively uses explicit directory grants and v2 wire layouts.
#ifdef SINO_EXT2_CANDIDATE
using TestFileStat=FileStatV2;
using TestCommitInfo=CommitInfoV2;
inline int TestFileReadAt(int h,u64 o,void* b,u32 n){return FileReadAtV2(h,o,b,n);}
inline int TestFileWriteAt(int h,u64 o,const void* b,u32 n){return FileWriteAtV2(h,o,b,n);}
inline int TestFileGetStat(int h,TestFileStat* s){return FileGetStatV2(h,s);}
inline int TestFilePublish(int h,TestCommitInfo* s){return FilePublishV2(h,s);}
// These raw output calls deliberately test output revalidation across sleeps.
inline int TestFileCommit(int h,TestCommitInfo* s){if(!s)return S_INVALID;*s={sizeof(*s),2};return api(SYS_FILE_COMMIT,h,(u32)s,sizeof(*s));}
inline int TestDirectoryCommit(int h,TestCommitInfo* s){if(!s)return S_INVALID;*s={sizeof(*s),2};return api(SYS_DIRECTORY_COMMIT,h,(u32)s,sizeof(*s));}
inline int TestFileStage(int h,const char* p,u32 absent){return absent?S_INVALID:FileStageV2(h,p,0,0,FILE_STAGE_EXPECT_ABSENT);}
struct TestFileInfo{char name[256];u64 size;u32 dir;};
inline int TestRoot(const char*& p,u32 rights){
  const char* roots[]={"/home/user","/boot"};
  for(auto root:roots){u32 n=strlen(root);u32 i=0;while(i<n&&p[i]==root[i])++i;
    if(i==n&&(!p[n]||p[n]=='/')){p+=n;if(*p=='/')++p;if(!*p)p=".";return GrantDirectory(root,rights);}}
  return S_DENIED;
}
inline int TestRead(const char* path,void* data,u32 capacity){
  int root=TestRoot(path,FS_LOOKUP|FS_READ);if(root<0)return root;
  int h=OpenAtV2(root,path,FS_READ);Close(root);if(h<0)return h;
  FileStatV2 s{};int result=FileGetStatV2(h,&s);
  if(result==0&&s.length>capacity)result=S_LIMIT;
  u32 done=0;while(result==0&&done<s.length){u32 n=(u32)(s.length-done);if(n>FILE_V2_IO_MAX)n=FILE_V2_IO_MAX;
    int r=FileReadAtV2(h,done,(u8*)data+done,n);if(r<=0){result=r?r:S_IO;break;}done+=(u32)r;}
  Close(h);return result<0?result:(int)done;
}
inline int TestWrite(const char* path,const void* data,u32 bytes){
  int root=TestRoot(path,FS_WORKSPACE_RIGHTS);if(root<0)return root;
  int old=OpenAtV2(root,path,FS_READ);FileStatV2 s{};int status=old>0?FileGetStatV2(old,&s):(old==S_NOTFOUND?S_OK:old);
  int stage=status<0?status:FileStageV2(root,path,old>0?old:0,s.change,old>0?0:FILE_STAGE_EXPECT_ABSENT);
  u32 done=0;status=stage<0?stage:S_OK;
  while(status==0&&done<bytes){u32 n=bytes-done;if(n>FILE_V2_IO_MAX)n=FILE_V2_IO_MAX;
    int r=FileWriteAtV2(stage,done,(const u8*)data+done,n);if(r<=0){status=r?r:S_IO;break;}done+=(u32)r;}
  CommitInfoV2 result{};if(status==0)status=FilePublishV2(stage,&result);
  if(stage>0)Close(stage);if(old>0)Close(old);Close(root);return status;
}
inline int TestMkdir(const char* p){int root=TestRoot(p,FS_WORKSPACE_RIGHTS);if(root<0)return root;int h=OpenAtV2(root,p,FS_LOOKUP,OPEN_CREATE|OPEN_EXCLUSIVE|OPEN_DIRECTORY);Close(root);if(h<0)return h;Close(h);return S_OK;}
inline int TestRemove(const char* p,u32 dir){int root=TestRoot(p,FS_WORKSPACE_RIGHTS);if(root<0)return root;int s=RemoveAt(root,p,dir);Close(root);return s;}
inline int TestMove(const char* a,const char* b){int x=TestRoot(a,FS_WORKSPACE_RIGHTS);if(x<0)return x;int y=TestRoot(b,FS_WORKSPACE_RIGHTS);int s=y<0?y:RenameAt(x,a,y,b);if(y>0)Close(y);Close(x);return s;}
inline int TestSync(){int root=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);if(root<0)return root;CommitInfoV2 s{};int r=DirectoryCommitV2(root,&s);Close(root);return r;}
inline int TestList(const char* p,TestFileInfo* out,u32 max){
  int root=TestRoot(p,FS_LOOKUP|FS_READ|FS_ENUM);if(root<0)return root;int dir=OpenAtV2(root,p,FS_LOOKUP|FS_READ|FS_ENUM,OPEN_DIRECTORY);Close(root);if(dir<0)return dir;
  u8 data[1024];DirPageV2 page{sizeof(page),2};page.buffer=(u32)data;page.capacity=sizeof(data);u32 count=0;int result=0;
  while(!page.done&&count<max){u64 previous=page.cursor;result=DirectoryReadV2(dir,&page);if(result<0)break;
    sino::directory_v2::Iterator it;result=it.reset(page,data,sizeof(data),previous);if(result<0)break;
    sino::directory_v2::EntryView e{};while(count<max&&it.next(e)){if(streq(e.name,".")||streq(e.name,".."))continue;
      TestFileInfo& o=out[count++];memcpy(o.name,e.name,e.name_bytes+1);o.size=0;o.dir=e.kind==DirectoryKindV2::Directory;
      int f=OpenAtV2(dir,e.name,FS_READ,o.dir?OPEN_DIRECTORY:0);if(f>0){FileStatV2 s{};int r=FileGetStatV2(f,&s);Close(f);if(r==0)o.size=s.length;else result=r;}else result=f;
      if(result<0)break;}
    if(result<0)break;
  }Close(dir);return result<0?result:(int)count;
}
#else
using TestFileStat=FileStat;using TestCommitInfo=CommitInfo;using TestFileInfo=FileInfo;
inline int TestRead(const char* p,void* b,u32 n){return Read(p,b,n);}
inline int TestWrite(const char* p,const void* b,u32 n){return Write(p,b,n);}
inline int TestMkdir(const char* p){return Mkdir(p);}
inline int TestRemove(const char* p,u32 d){return Remove(p,d);}
inline int TestSync(){return Sync();}
inline int TestList(const char* p,TestFileInfo* b,u32 n){return List(p,b,n);}
inline int TestMove(const char* a,const char* b){return api(SYS_MOVE,(u32)a,(u32)b,0);}
inline int TestFileReadAt(int h,u32 o,void* b,u32 n){return FileReadAt(h,o,b,n);}
inline int TestFileWriteAt(int h,u32 o,const void* b,u32 n){return FileWriteAt(h,o,b,n);}
inline int TestFileGetStat(int h,TestFileStat* s){return FileGetStat(h,s);}
inline int TestFilePublish(int h,TestCommitInfo* s){return FilePublish(h,s);}
inline int TestFileCommit(int h,TestCommitInfo* s){return FileCommit(h,s);}
inline int TestDirectoryCommit(int h,TestCommitInfo* s){return DirectoryCommit(h,s);}
inline int TestFileStage(int h,const char* p,u32 r){return FileStage(h,p,r);}
#endif
#endif
