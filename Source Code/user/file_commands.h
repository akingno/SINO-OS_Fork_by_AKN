#ifndef SINO_FILE_COMMANDS_H
#define SINO_FILE_COMMANDS_H
#include "fs_client.h"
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
static constexpr int NotAFileCommand = 1;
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
inline int list(const CommandView& cli,int root) {
  bool all=false,longForm=false;u32 index=1;
  if(index<cli.argc&&arg(cli,index)[0]=='-') {
    const char* opt=arg(cli,index++);
    if(!streq(opt,"-a")&&!streq(opt,"-l")&&!streq(opt,"-la")&&!streq(opt,"-al")){return S_INVALID;}
    for(++opt;*opt;++opt){all|=*opt=='a';longForm|=*opt=='l';}
  }
  if(cli.argc>index+1){return S_INVALID;}
  Handle directory(OpenAtV2(root,index<cli.argc?arg(cli,index):".",FS_READ|FS_ENUM|FS_LOOKUP,OPEN_DIRECTORY));
  if(directory.value<0){return directory.value;}
  DirPageV2 page{sizeof(page),DIRECTORY_V2_VERSION};page.buffer=(u32)buffer;page.capacity=4096;
  for(;;) {
    u64 cursor=page.cursor;int s=DirectoryReadV2(directory.value,&page);if(s<0){return s;}
    sino::directory_v2::Iterator entries;s=entries.reset(page,buffer,4096,cursor);if(s<0){return s;}
    sino::directory_v2::EntryView entry{};
    while(entries.next(entry)) {
      if(!all&&entry.name[0]=='.'){continue;}
      char name[1021];s=sino::fs_client::display_name(entry,name,sizeof(name));if(s<0){return s;}
      bool isDirectory=entry.kind==DirectoryKindV2::Directory;
      if(longForm || entry.kind==DirectoryKindV2::Unknown) {
        Handle file(OpenAtV2(directory.value,entry.name,FS_READ,isDirectory?OPEN_DIRECTORY:0));
        if(file.value==S_ISDIR){file.value=OpenAtV2(directory.value,entry.name,FS_READ,OPEN_DIRECTORY);}
        FileStatV2 st{};int detail=file.value<0?file.value:FileGetStatV2(file.value,&st);
        if(detail==S_OK){isDirectory=st.kind==FILE_DIRECTORY;}
        if(longForm){
          if(detail<0){char error[12];number(0u-(u32)detail,error);if(put("? error -")<0||put(error)<0||put(" ")<0){return S_IO;}}
          else {char number[21];process_number(st.length,number);if(put(isDirectory?"d ":"f ")<0||put(number)<0||put(" ")<0){return S_IO;}}
        }
      }
      if(put(name)<0||(isDirectory&&put("/")<0)||put("\n")<0){return S_IO;}
    }
    if(entries.status()<0){return entries.status();}if(page.done){return S_OK;}
  }
}
inline int execute(const CommandView& cli) {
  const char* cmd=arg(cli,0);int root=StartDirectory();
  bool cp=streq(cmd,"cp")||streq(cmd,"cp-boot"),mv=streq(cmd,"mv");
  bool echo=streq(cmd,"echo>")||streq(cmd,"echo>>");
  bool recognized=cp||mv||echo||streq(cmd,"ls")||streq(cmd,"ls-boot")||streq(cmd,"cat")||streq(cmd,"cat-boot")||streq(cmd,"touch")||streq(cmd,"mkdir")||streq(cmd,"rm")||streq(cmd,"rmdir");
  if(!recognized){return NotAFileCommand;}
  if(streq(cmd,"ls-boot")||streq(cmd,"cat-boot")) root=StartBootDirectory();
  if(root<=0){return root<0?root:S_BADHANDLE;}
  if(streq(cmd,"ls")||streq(cmd,"ls-boot")){return list(cli,root);}
  if((echo&&cli.argc<2)||(!echo&&cli.argc!=(cp||mv?3u:2u))){return S_INVALID;}
  const char* path=arg(cli,1);
  if(cp||mv) {
    int s=destination(root,path,arg(cli,2));if(s<0){return s;}
    if(mv){return RenameAt(root,path,root,target);}
    Handle source(OpenAtV2(streq(cmd,"cp-boot")?StartBootDirectory():root,path,FS_READ));
    return source.value<0?source.value:replace(root,target,source.value,nullptr,0);
  }
  if(echo) {
    EchoText output{};int bytes=output.render(cli.argv+2,cli.argc-2);char* text=output.data;if(bytes<0){return bytes;}
    if(streq(cmd,"echo>")){return replace(root,path,0,text,(u32)bytes);}
    Handle file(OpenAtV2(root,path,FS_WRITE,OPEN_CREATE));if(file.value<0){return file.value;}
    u32 done=0;while(done<(u32)bytes){int n=FileAppendV2(file.value,text+done,(u32)bytes-done>65536?65536:(u32)bytes-done);if(n<=0){return n<0?n:S_IO;}done+=(u32)n;}return S_OK;
  }
  if(streq(cmd,"rm")||streq(cmd,"rmdir")){return RemoveAt(root,path,streq(cmd,"rmdir"));}
  if(streq(cmd,"touch")||streq(cmd,"mkdir")) {
    bool dir=streq(cmd,"mkdir");Handle file(OpenAtV2(root,path,dir?FS_LOOKUP:FS_WRITE,OPEN_CREATE|(dir?OPEN_EXCLUSIVE|OPEN_DIRECTORY:0)));
    return file.value<0?file.value:S_OK;
  }
  Handle file(OpenAtV2(root,path,FS_READ));if(file.value<0){return file.value;}
  u64 offset=0;for(;;){int n=FileReadAtV2(file.value,offset,buffer,sizeof(buffer));if(n<0){return n;}if(!n){return S_OK;}
    for(int i=0;i<n;++i){if((buffer[i]<32&&buffer[i]!='\n'&&buffer[i]!='\t')||buffer[i]==127){buffer[i]='?';}}
    for(u32 at=0;at<(u32)n;){u32 count=(u32)n-at;if(count>4096)count=4096;u32 written;int s=StreamWriteAllFor(cli.out,buffer+at,count,300,&written);if(s<0){return s;}at+=written;}offset+=(u32)n;}
}
}
#endif
