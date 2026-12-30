#pragma once

namespace tee_command {
using file_commands::Handle;

inline bool matches(const StreamInfo& stream,u64 mount,u64 key) {
  return stream.type==STREAM_FILE && stream.mount_id==mount && stream.object_key==key;
}

struct Target {
  Handle old{0}, file{0}, stream{0};
  u64 offset=0;
  bool conflict=false;

  int open(const char* path,bool append,const StreamInfo& in,const StreamInfo& out) {
    int root=StartDirectory();
    FileStatV2 st{};
    // Pin the observed object for conditional replacement. For append, check
    // the actual writable handle before deriving a stream (no truncation).
    if (append) {
      file.value=OpenAtV2(root,path,FS_READ|FS_WRITE,OPEN_CREATE);
      if (file.value<0) { return file.value; }
      int rc=FileGetStatV2(file.value,&st);
      if (rc<0) { return rc; }
    } else {
      int rc=pavonis::replacement::observe(root,path,old.value,st);
      if (rc<0) { return rc; }
    }
    int h=append ? file.value : old.value;
    if (h>0) {
      conflict=matches(in,st.mount_id,st.object_key) || matches(out,st.mount_id,st.object_key);
      if (conflict) return S_INVALID;
    }
    if (append) {
      stream.value=FileStream(h,STREAM_MODE_APPEND);
      return stream.value<0 ? stream.value : S_OK;
    }
    file.value=pavonis::replacement::stage(root,path,h,st);
    return file.value<0 ? file.value : S_OK;
  }

  int write(const u8* data,u32 size) {
    while (size) {
      u32 request=size;
#ifdef PAVONIS_SHELL_BRIDGE
      // ext2 reserves an entire append before writing. Force one short
      // transfer on the private test disk, then submit the real suffix.
      if (stream.value>0 && !offset && size>1024 && getenv("PAVONIS_TEST_TEE_SHORT")) request=1024;
#endif
      int n=stream.value>0 ? StreamWriteBlocking(stream.value,data,request,0)
                           : FileWriteAtV2(file.value,offset,data,request);
      if (n<=0) return n ? n : S_IO;
      offset+=(u32)n;
      data+=n;
      size-=(u32)n;
    }
    return S_OK;
  }
};

inline void report(const char* step,int rc,const char* path) {
  char code[12];
  number(0u-(u32)rc,code);
  diagnostic("tee: ",step," error -",code,": /",path," (",StatusText(rc),")");
}

inline int execute(const CommandView& cli,u32 input,const StreamInfo& out) {
  filter_args::Inputs args{};
  if (!filter_args::parse(cli.argc,cli.argv,args)) {
    diagnostic("usage: ",shell_command("tee")->usage);
    return 2;
  }
  const char* path=cli.argv[args.first];
  StreamInfo in{};
  int rc=QueryStreamInfo(input,&in);
  if (rc<0) { report("input",rc,path); return 1; }
  if (in.type==STREAM_FILE && matches(out,in.mount_id,in.object_key)) {
    diagnostic("tee: stdin and stdout are the same file");
    return 1;
  }
  Target target;
  int file=target.open(path,args.append,in,out);
  if (target.conflict) {
    diagnostic("tee: target and stream are the same file: /",path);
    return 1;
  }
  if (file<0) report("open",file,path);
  int output=S_OK;
  bool eof=false;
  while (file==S_OK || output==S_OK) {
    auto* data=file_commands::buffer;
    int n=StreamReadBlocking(input,data,sizeof(file_commands::buffer),0);
    if (n<0) { report("input",n,path); break; }
    if (!n) { eof=true; break; }
    // Each sink retries only its own suffix. Never replay a block to the
    // other sink, even when the failing sink accepted a partial write.
    if (output==S_OK) {
      output=shell_write(cli.out,data,n,out.type);
      if (output<0 && output!=S_CLOSED) report("stdout",output,path);
    }
    if (file==S_OK) {
      file=target.write(data,n);
      if (file<0) report("write",file,path);
    }
  }
  CommitInfoV2 result{};
  if (!args.append && file==S_OK && eof) {
    file=FilePublishV2(target.file.value,&result);
    if (file<0) report("publish",file,path);
  }
  // Even an interrupted append can leave a visible prefix or a new file.
  if ((args.append && target.file.value>0) || (!args.append && file==S_OK && eof)) {
#ifdef PAVONIS_SHELL_BRIDGE
    if (getenv("PAVONIS_TEST_TEE_COMMIT")) { Log("TEE COMMIT ARM\n"); Yield(100); }
#endif
    rc=args.append ? CommitWorkspace(&result) : FileCommitV2(target.file.value,&result);
    if (rc==S_OK && !result.durable) rc=S_IO;
    if (rc<0) { report("commit",rc,path); return 1; }
  }
  return eof && file==S_OK && output==S_OK ? 0 : 1;
}
}
