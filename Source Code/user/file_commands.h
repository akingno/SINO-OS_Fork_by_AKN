#ifndef SINO_FILE_COMMANDS_H
#define SINO_FILE_COMMANDS_H
#include "fs_client.h"
#include "path_args.h"
// Strict command worker: all authority arrives through explicit startup handles.
struct CommandView { u32 argc, out; char** argv; };
namespace file_commands {
struct EchoText {
  char* data;
  u32 capacity;
  int render(char** args, u32 count) {
    capacity=1;
    for (u32 i=0;i<count;++i) capacity+=strlen(args[i])+1;
    data=(char*)malloc(capacity);
    return data ? shell_echo(args,count,data,capacity) : S_NOMEM;
  }
  ~EchoText() { free(data); }
};
static constexpr int NotAFileCommand=1, Partial=2;
using Report=void (*)(const char*,int);
struct Handle {
  int value;
  explicit Handle(int h) : value(h) {}
  ~Handle() { if (value > 0) { Close(value); } }
};
static u8 buffer[65536];
static char target[FILE_V2_PATH_BYTES];
inline const char* arg(const CommandView& cli,u32 i) { return cli.argv[i]; }
inline bool unchanged(const FileStatV2& a,const FileStatV2& b) {
  return sino::file_v2::same_file(a,b)&&a.change==b.change&&a.length==b.length;
}
inline int transfer(int from,int to,const FileStatV2& version) {
  u64 offset=0;
  while(offset<version.length) {
    FileStatV2 now; int s=FileGetStatV2(from,&now);
    if(s<0){return s;}if(!unchanged(version,now)){return S_CHANGED;}
    u32 bytes=version.length-offset>sizeof(buffer)?sizeof(buffer):(u32)(version.length-offset);
    int got=FileReadAtV2(from,offset,buffer,bytes);
    if(got<=0){return got<0?got:S_CHANGED;}
    s=FileGetStatV2(from,&now);if(s<0){return s;}if(!unchanged(version,now)){return S_CHANGED;}
    u32 done=0;
    while(done<(u32)got) {
      int n=FileWriteAtV2(to,offset+done,buffer+done,(u32)got-done);
      if(n<=0){return n<0?n:S_IO;}done+=(u32)n;
    }
    offset+=(u32)got;
    Yield(0);
  }
  FileStatV2 now;int s=FileGetStatV2(from,&now);
  return s<0?s:unchanged(version,now)?S_OK:S_CHANGED;
}
inline int destination(int root,const char* source,const char* dest) {
  u32 bytes=0;int s=sino::fs_client::path_length(dest,bytes);if(s<0){return s;}
  Handle directory(OpenAtV2(root,dest,FS_LOOKUP,OPEN_DIRECTORY));
  if(directory.value>0){return sino::fs_client::copy_destination(source,dest,target,sizeof(target));}
  if(directory.value!=S_NOTFOUND&&directory.value!=S_NOTDIR){return directory.value;}
  memcpy(target,dest,bytes+1);return S_OK;
}
inline int replace(int root,const char* path,int source,const char* text,u32 bytes) {
  // Both observations remain pinned through stage creation and publication.
  Handle old(OpenAtV2(root,path,FS_READ));FileStatV2 previous{},version{};
  if(old.value<0&&old.value!=S_NOTFOUND){return old.value;}
  int s=old.value>0?FileGetStatV2(old.value,&previous):S_OK;if(s<0){return s;}
  if(source>0){s=FileGetStatV2(source,&version);if(s<0){return s;}
    if(old.value>0&&sino::file_v2::same_file(version,previous)){return S_INVALID;}}
  Handle stage(FileStageV2(root,path,old.value>0?old.value:0,previous.change,old.value>0?0:FILE_STAGE_EXPECT_ABSENT));
  if(stage.value<0){return stage.value;}
  if(source>0){s=transfer(source,stage.value,version);}
  else {u32 at=0;while(at<bytes){int n=FileWriteAtV2(stage.value,at,text+at,bytes-at>65536?65536:bytes-at);if(n<=0){return n<0?n:S_IO;}at+=(u32)n;}}
  if(s<0){return s;}
  CommitInfoV2 result{};return FilePublishV2(stage.value,&result);
}
}
#include "list_directory.h"
namespace file_commands {
// The root handle stays the anchor for every prefix. Opening relative to
// the previous child instead would reject ".." at each new grant boundary.
inline int parents(int root,char* path,u32 start) {
  for (u32 i=start;path[i];) {
    while (path[i]=='/') ++i;
    if (!path[i]) break;
    while (path[i] && path[i]!='/') ++i;
    const char saved=path[i];
    path[i]=0;
    Handle dir(OpenAtV2(root,path,FS_LOOKUP,OPEN_DIRECTORY|OPEN_CREATE));
    path[i]=saved;
    if (dir.value<0) return dir.value;
  }
  return S_OK;
}

inline int changePath(int root,path_args::Kind op,bool recursiveParents,const char* cwd,const char* name) {
  using path_args::Kind;
  // Keep the operand spelling for errors. Never normalize components
  // before the VFS has resolved them, even for paths containing file/..
  const char* base=cwd;
  if (name[0]=='~' && (!name[1] || name[1]=='/')) {
    base="";
    const char* rest=name+1;
    while (*rest=='/') ++rest;
    if (!*rest) name="/home/user";
    else { base="home/user"; name=rest; }
  }
  int rc=sino::fs_client::join_path(base,name,target,sizeof(target));
  if (rc<0) return rc;
  if (op==Kind::Remove || op==Kind::Rmdir) return RemoveAt(root,target,op==Kind::Rmdir);
  if (recursiveParents) {
    u32 start=(*name=='/' || !*base) ? 0 : strlen(base)+1;
    return parents(root,target,start);
  }
  const bool dir=op==Kind::Mkdir;
  Handle file(OpenAtV2(root,target,dir?FS_LOOKUP:FS_WRITE,
                      OPEN_CREATE|(dir?OPEN_EXCLUSIVE|OPEN_DIRECTORY:0)));
  return file.value<0 ? file.value : S_OK;
}

inline int changePaths(const CommandView& cli,int root,path_args::Kind op,Report report) {
  // gsh passes its actual cwd separately from user-controlled PWD.
  const bool withBase=cli.argc>=3 && streq(cli.argv[1],"--cwd");
  path_args::Options options{};
  if (!path_args::parse(op,cli.argc,cli.argv,options,withBase?3:1)) return S_INVALID;
  int firstError=S_OK;
  for (u32 i=options.first;i<cli.argc;++i) {
    const char* name=arg(cli,i);
    int rc=changePath(root,op,options.parents,withBase?cli.argv[2]:"",name);
    if (rc<0) {
      if (!firstError) firstError=rc;
      if (report) report(name,rc);
    }
  }
  return firstError && report ? Partial : firstError;
}

inline int execute(const CommandView& cli,Report report=nullptr) {
  const char* cmd=arg(cli,0);int root=StartDirectory();
  bool cp=streq(cmd,"cp"),mv=streq(cmd,"mv");
  bool echo=streq(cmd,"echo>");
  const auto op=path_args::kind(cmd);
  bool recognized=cp||mv||echo||streq(cmd,"ls")||op!=path_args::Kind::Other;
  if(!recognized){return NotAFileCommand;}
  if(root<=0){return root<0?root:S_BADHANDLE;}
  if(op!=path_args::Kind::Other) return changePaths(cli,root,op,report);
  if(streq(cmd,"ls")){return listing::list(cli,root,report);}
  if((echo&&cli.argc<2)||(!echo&&cli.argc!=(cp||mv?3u:2u))){return S_INVALID;}
  const char* path=arg(cli,1);
  if(cp||mv) {
    int s=destination(root,path,arg(cli,2));if(s<0){return s;}
    if(mv){return RenameAt(root,path,root,target);}
    Handle source(OpenAtV2(root,path,FS_READ));
    return source.value<0?source.value:replace(root,target,source.value,nullptr,0);
  }
  if(echo) {
    EchoText output{};int bytes=output.render(cli.argv+2,cli.argc-2);char* text=output.data;if(bytes<0){return bytes;}
    return replace(root,path,0,text,(u32)bytes);
  }
  return S_INVALID;
}
}
#endif
