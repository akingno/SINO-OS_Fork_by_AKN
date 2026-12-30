#ifndef PAVONIS_FILE_COMMANDS_H
#define PAVONIS_FILE_COMMANDS_H
#include "../platform/include/fs_client.h"
#include "../platform/include/replacement.h"
#include "path_args.h"
#include "../platform/include/conditional_file.h"
#include "../platform/include/directory_walk.h"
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
static pavonis::walk::Workspace traversal;
template<class Visit>
int walkTree(int root,const char* cwd,const char* path,Visit visit) {
  pavonis::file_v2::NativeTransport transport;
  pavonis::file_v2::Client client(transport);
  return pavonis::walk::tree(client,root,cwd,path,traversal,visit);
}
inline const char* arg(const CommandView& cli,u32 i) { return cli.argv[i]; }
inline bool unchanged(const FileStatV2& a,const FileStatV2& b) {
  return pavonis::file_v2::same_file(a,b)&&a.change==b.change&&a.length==b.length;
}
using Guard=pavonis::file_v2::Conditional;
inline int transfer(int from,int to,const FileStatV2& version,Guard* guard) {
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
      int n=guard ? pavonis::file_v2::Client(*guard).write(to,offset+done,buffer+done,(u32)got-done)
                  : FileWriteAtV2(to,offset+done,buffer+done,(u32)got-done);
      if(n<=0){return n<0?n:S_IO;}done+=(u32)n;
    }
    offset+=(u32)got;
    Yield(0);
  }
  FileStatV2 now;int s=FileGetStatV2(from,&now);
  return s<0?s:unchanged(version,now)?S_OK:S_CHANGED;
}
inline int destination(int root,const char* source,const char* dest) {
  u32 bytes=0;int s=pavonis::fs_client::path_length(dest,bytes);if(s<0){return s;}
  Handle directory(OpenAtV2(root,dest,FS_LOOKUP,OPEN_DIRECTORY));
  if(directory.value>0){return pavonis::fs_client::copy_destination(source,dest,target,sizeof(target));}
  if(directory.value!=S_NOTFOUND&&directory.value!=S_NOTDIR){return directory.value;}
  memcpy(target,dest,bytes+1);return S_OK;
}
inline int replace(int root,const char* path,int source,Guard* guard=nullptr) {
  // Both observations remain pinned through stage creation and publication.
  Handle old(0); FileStatV2 previous{},version{};
  int s=pavonis::replacement::observe(root,path,old.value,previous);
  if (s<0) { return s; }
  s=FileGetStatV2(source,&version);if(s<0){return s;}
    if(old.value>0&&pavonis::file_v2::same_file(version,previous)){return S_INVALID;}
  if (guard && (version.mount_id!=guard->mount() || (old.value>0 && previous.mount_id!=guard->mount()))) {
    return S_CROSSDEV;
  }
  Handle stage(pavonis::replacement::stage(root,path,old.value,previous));
  if(stage.value<0){return stage.value;}
  s=transfer(source,stage.value,version,guard);
  if(s<0){return s;}
  CommitInfoV2 result{};
  if (guard) { return pavonis::file_v2::Client(*guard).publish(stage.value,&result); }
  return FilePublishV2(stage.value,&result);
}
inline const char* displayPath(const char* resolved,const char* name,const char* current) {
  if (*name=='/' || (*name=='~' && (!name[1] || name[1]=='/'))) { return resolved; }
  return *current ? resolved+strlen(current)+1 : resolved;
}
inline int resolve(const char* cwd,const char* name,char* target,u32* start=nullptr) {
  const char* base=cwd;
  if (name[0]=='~' && (!name[1] || name[1]=='/')) {
    base="";
    const char* rest=name+1;
    while (*rest=='/') ++rest;
    if (!*rest) name="/home/user";
    else { base="home/user"; name=rest; }
  }
  if (start) { *start=(*name=='/' || !*base) ? 0 : strlen(base)+1; }
  return pavonis::fs_client::join_path(base,name,target,FILE_V2_PATH_BYTES);
}
}
#include "list_directory.h"
#include "find.h"
#include "du.h"
#include "recursive.h"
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
  u32 start=0;
  int rc=resolve(cwd,name,target,&start);
  if (rc<0) return rc;
  if (op==Kind::Remove || op==Kind::Rmdir) return RemoveAt(root,target,op==Kind::Rmdir);
  if (recursiveParents) {
    return parents(root,target,start);
  }
  const bool dir=op==Kind::Mkdir;
  Handle file(OpenAtV2(root,target,dir?FS_LOOKUP:FS_WRITE,
                      OPEN_CREATE|(dir?OPEN_EXCLUSIVE|OPEN_DIRECTORY:0)));
  return file.value<0 ? file.value : S_OK;
}

inline int changePaths(const CommandView& cli,int root,path_args::Kind op,Report report) {
  // pvsh passes its actual cwd separately from user-controlled PWD.
  const bool withBase=cli.argc>=3 && streq(cli.argv[1],"--cwd");
  path_args::Options options{};
  if (!path_args::parse(op,cli.argc,cli.argv,options,withBase?3:1)) return S_INVALID;
  const char* cwd=withBase?cli.argv[2]:"";
  if (options.recursive || op==path_args::Kind::Copy) {
    return recursive::execute(cli,root,cwd,options,op==path_args::Kind::Copy,report);
  }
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
  bool mv=streq(cmd,"mv");
  const auto op=path_args::kind(cmd);
  bool recognized=mv||streq(cmd,"du")||streq(cmd,"find")||streq(cmd,"ls")||op!=path_args::Kind::Other;
  if(!recognized){return NotAFileCommand;}
  if(root<=0){return root<0?root:S_BADHANDLE;}
  if(op!=path_args::Kind::Other) return changePaths(cli,root,op,report);
  if (streq(cmd,"du")) { return disk_usage::run(cli,root,report); }
  if (streq(cmd,"find")) { return finding::run(cli,root,report); }
  if(streq(cmd,"ls")){return listing::list(cli,root,report);}
  if(cli.argc!=3) return S_INVALID;
  const char* path=arg(cli,1);
  int s=destination(root,path,arg(cli,2));if(s<0) return s;
  return RenameAt(root,path,root,target);
}
}
#endif
