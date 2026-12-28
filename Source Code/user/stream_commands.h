#pragma once
#include "filter_args.h"
#include "line_filters.h"
// gcmd filters share the file worker buffer. Pipe output is binary transparent.
namespace stream_commands {
struct Line {
  u8* data;
  u32 used, capacity;
  ~Line() { free(data); }
  bool append(u8 c) {
    if (used==capacity) {
      u32 next=capacity ? capacity*2 : 256;
      if (next<=capacity) return false;
      auto* p=static_cast<u8*>(realloc(data,next));
      if (!p) return false;
      data=p; capacity=next;
    }
    data[used++]=c;
    return true;
  }
};
using Writer=int (*)(const void*,u32);
static constexpr int SameFile=3;
static int output(u32 out,Writer write,bool terminal,u8* data,u32 bytes) {
  if (terminal) {
    for (u32 i=0;i<bytes;++i) {
      u8 c=data[i];
      if ((c<32 && c!='\n' && c!='\t') || c==127) data[i]='?';
    }
  }
  return write ? write(data,bytes) : StreamWriteAll(out,data,bytes);
}
struct Result {
  bool matched=false;
  int writeError=0;
};
static int consume(const CommandView& cli,u32 input,Writer write,const StreamInfo& outputInfo,
                   const filter_args::Inputs& inputs,const char* path,Result& result) {
  const bool grep=inputs.command==filter_args::Kind::Grep;
  const bool count=inputs.command==filter_args::Kind::Wc;
  const bool fromFile=!filter_args::stdinOperand(path);
  file_commands::Handle file(fromFile ? OpenAtV2(StartDirectory(),path,FS_READ) : 0);
  if (file.value<0) return file.value;
  const bool head=inputs.command==filter_args::Kind::Head;
  const bool tail=inputs.command==filter_args::Kind::Tail;
  u32 remaining=inputs.lines;
  FileStatV2 st{};
  if (fromFile && (head || tail || outputInfo.type==STREAM_FILE)) {
    int rc=FileGetStatV2(file.value,&st);
    if (rc<0) return rc;
    if (st.kind==FILE_DIRECTORY) return S_ISDIR;
  }
  if ((head || tail) && !remaining) return S_OK;
  if (outputInfo.type==STREAM_FILE) {
    u64 mount,key,length;
    if (fromFile) {
      mount=st.mount_id; key=st.object_key; length=st.length;
    } else {
      StreamInfo st{};
      int rc=QueryStreamInfo(input,&st);
      if (rc<0) return rc;
      mount=st.mount_id; key=st.object_key; length=st.length;
    }
    // A lone wc reads to EOF before writing. Multiple inputs can feed
    // earlier output back into a later operand even if it started empty.
    const bool multiple=inputs.end-inputs.first>1;
    if ((multiple || (length && !count)) && mount==outputInfo.mount_id && key==outputInfo.object_key) {
      return SameFile;
    }
  }
  const bool terminal=outputInfo.type==STREAM_TERMINAL;
  auto emit=[&](u8* data,u32 size) {
    int rc=output(cli.out,write,terminal,data,size);
    if (rc<0) result.writeError=rc;
    return rc;
  };
  if (tail) return fromFile ? line_filters::fileTail(file.value,st.length,remaining,emit)
                            : line_filters::streamTail(input,remaining,emit);
  const char* pattern=grep ? inputs.pattern : "";
  const u32 size=strlen(pattern);
  Line row{};
  bool word=false;
  u64 bytes=0, words=0, lines=0;
  auto* data=file_commands::buffer;
  for (;;) {
    constexpr u32 capacity=sizeof(file_commands::buffer);
    int n=fromFile ? FileReadAtV2(file.value,bytes,data,capacity) :
                     StreamReadBlocking(input,data,capacity,0);
    if (n<0) return n;
    bytes+=(u32)n;
    if (!count && !grep) {
      if (!n) return 0;
      if (head) {
        for (int i=0;i<n;++i)
          if (data[i]=='\n' && !--remaining) return emit(data,(u32)i+1);
      }
      int rc=emit(data,n);
      if (rc<0) return rc;
      continue;
    }
    for (int i=0;i<n || (!n && row.used);++i) {
      const u8 c=n ? data[i] : 0;
      if (count) {
        if (c=='\n') ++lines;
        bool space=c==' ' || (c>=9 && c<=13);
        if (!word && !space) ++words;
        word=!space;
        continue;
      }
      if (n && !row.append(c)) return S_NOMEM;
      if (n && c!='\n') continue;
      const u32 end=row.used-(n ? 1u : 0u);
      for (u32 at=0;at+size<=end;++at) {
        u32 k=0;
        while (k<size && row.data[at+k]==(u8)pattern[k]) ++k;
        if (k!=size) continue;
        int rc=emit(row.data,row.used);
        if (rc<0) return rc;
        result.matched=true;
        break;
      }
      row.used=0;
    }
    if (!n) break;
  }
  if (grep) return S_OK;
  const u64 fields[]={lines,words,bytes};
  for (u32 i=0;i<3;++i) {
    char text[21];
    process_number(fields[i],text);
    int rc=put(text);
    if (rc>=0) rc=put(i==2 ? "\n" : " ");
    if (rc<0) return result.writeError=rc;
  }
  return S_OK;
}
using Report=int (*)(const char*,int);
static int execute(const CommandView& cli,u32 input,Writer write=nullptr,const StreamInfo* info=nullptr,
                   Report report=nullptr) {
  filter_args::Inputs inputs{};
  if (!filter_args::parse(cli.argc,cli.argv,inputs)) return 2;
  StreamInfo queried{};
  if (!info) {
    int rc=QueryStreamInfo(cli.out,&queried);
    if (rc<0) return rc;
    info=&queried;
  }
  Result result{};
  bool failed=false;
  u32 i=inputs.first;
  do {
    const char* path=i<inputs.end ? cli.argv[i] : "-";
    int rc=consume(cli,input,write,*info,inputs,path,result);
    if (result.writeError) return result.writeError;
    if (rc!=S_OK) {
      if (!report) return rc;
      int error=report(path,rc);
      if (error<0) return error;
      failed=true;
    }
  } while (++i<inputs.end);
  return failed || (inputs.pattern && !result.matched) ? 1 : 0;
}
}
