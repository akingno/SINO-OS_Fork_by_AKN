#pragma once
#include "filter_args.h"
#include "../platform/include/output.h"
#include "line_filters.h"
#include "order_filters.h"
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
static constexpr int Usage=5;
struct Output {
  u32 handle;
  Writer writer;
  bool terminal;
  pavonis::Output* pending;
  int read(int input,void* data,u32 bytes) {
    return pending ? pending->read(input,data,bytes) : StreamReadBlocking(input,data,bytes,0);
  }
  int error=0;
  int send(const void* data,u32 bytes) {
    if (error<0) return error;
    int rc=writer ? writer(data,bytes) : StreamWriteAll(handle,data,bytes);
    if (rc<0) error=rc;
    return rc;
  }
  int data(u8* bytes,u32 size) {
    if (terminal) {
      for (u32 i=0;i<size;++i) {
        u8 c=bytes[i];
        if ((c<32 && c!='\n' && c!='\t') || c==127) bytes[i]='?';
      }
    }
    return send(bytes,size);
  }
  void number(u64 value,char suffix=0) {
    char text[22];
    process_number(value,text);
    u32 n=strlen(text);
    if (suffix) text[n++]=suffix;
    send(text,n);
  }
  void label(const char* path) {
    if (!filter_args::stdinOperand(path)) send("/",1);
    if (!terminal) { send(path,strlen(path)); return; }
    // Path storage belongs to argv. Never sanitize it in place.
    while (*path) {
      u8 part[128];
      u32 n=0;
      while (*path && n<sizeof(part)) {
        u8 c=*path++;
        part[n++]=c<32 || c==127 ? '?' : c;
      }
      if (send(part,n)<0) return;
    }
  }
};
struct Counts {
  u64 lines=0, words=0, bytes=0;
  void add(const Counts& value) {
    lines+=value.lines;
    words+=value.words;
    bytes+=value.bytes;
  }
  void print(Output& out,u32 columns,const char* path,bool total=false) const {
    const u64 fields[]={lines,words,bytes};
    bool space=false;
    for (u32 i=0;i<3;++i) {
      if (!(columns & (1u<<i))) continue;
      if (space) out.send(" ",1);
      out.number(fields[i]);
      space=true;
    }
    if (total) out.send(" total",6);
    else if (path) { out.send(" ",1); out.label(path); }
    out.send("\n",1);
  }
};
struct Result {
  Counts total;
  bool matched=false;
  u64 catLine=0;
  bool lineStart=true;

  int numbered(Output& out,u8* data,u32 size) {
    u32 start=0;
    while (start<size) {
      if (lineStart) out.number(++catLine,'\t');
      u32 end=start;
      while (end<size && data[end]!='\n') ++end;
      lineStart=end<size;
      if (lineStart) ++end;
      if (out.data(data+start,end-start)<0) return out.error;
      start=end;
    }
    return S_OK;
  }
};
inline u8 fold(u8 c) { return c>='A' && c<='Z' ? c+('a'-'A') : c; }
static bool contains(const u8* data,u32 length,const char* pattern,u32 size,bool ignoreCase) {
  if (size>length) return false;
  for (u32 at=0;at<=length-size;++at) {
    u32 k=0;
    while (k<size) {
      u8 a=data[at+k], b=(u8)pattern[k];
      if (ignoreCase ? fold(a)!=fold(b) : a!=b) break;
      ++k;
    }
    if (k==size) return true;
  }
  return false;
}
static void sourcePrefix(Output& out,const filter_args::Inputs& inputs,const char* path) {
  if (inputs.multiple()) { out.label(path); out.send(":",1); }
}
static int statPath(Output& out,const char* path) {
  const int root=StartDirectory();
  file_commands::Handle object(OpenAtV2(root,path,FS_READ));
  if (object.value==S_ISDIR)
    object.value=OpenAtV2(root,path,FS_READ,OPEN_DIRECTORY);
  if (object.value<0) return object.value;
  FileStatV2 st{};
  int rc=FileGetStatV2(object.value,&st);
  if (rc<0) return rc;
  if (st.kind!=FILE_DIRECTORY && st.kind!=FILE_REGULAR) return S_INVALID;

  // Use one observation for all fields, including sparse allocation and identity.
  auto text=[&](const char* s) { out.send(s,strlen(s)); };
  out.label(path);
  text(st.kind==FILE_DIRECTORY ? ": type=directory" : ": type=file");
  text(" length="); out.number(st.length);
  text(" allocated_bytes="); out.number(st.allocated_bytes);
  text(" mount_id="); out.number(st.mount_id);
  text(" object_key="); out.number(st.object_key);
  text(" change="); out.number(st.change);
  text(" readonly="); out.number(st.readonly,'\n');
  return out.error;
}
static int consume(Output& out,u32 input,const StreamInfo& outputInfo,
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
    const bool multiple=inputs.multiple();
    if ((multiple || (length && !count)) && mount==outputInfo.mount_id && key==outputInfo.object_key) {
      return SameFile;
    }
  }
  if (inputs.command==filter_args::Kind::Uniq || inputs.command==filter_args::Kind::Sort)
    return order_filters::execute(file.value,input,out,inputs);
  auto emit=[&](u8* data,u32 size) { return out.data(data,size); };
  if (tail) return fromFile ? line_filters::fileTail(file.value,st.length,remaining,emit)
                            : line_filters::streamTail(input,remaining,emit);
  const u32 size=grep ? strlen(inputs.pattern) : 0;
  Line row{};
  Counts counts{};
  u64 selected=0;
  bool word=false;
  auto* data=file_commands::buffer;
  for (;;) {
    constexpr u32 capacity=sizeof(file_commands::buffer);
    int n=fromFile ? FileReadAtV2(file.value,counts.bytes,data,capacity) :
                     out.read(input,data,capacity);
    if (n<0) return n;
    counts.bytes+=(u32)n;
    if (!count && !grep) {
      if (!n) return S_OK;
      if (head) {
        for (int i=0;i<n;++i)
          if (data[i]=='\n' && !--remaining) return emit(data,(u32)i+1);
      }
      int rc=inputs.number ? result.numbered(out,data,n) : emit(data,n);
      if (rc<0) return rc;
      continue;
    }
    for (int i=0;i<n || (!n && row.used);++i) {
      const u8 c=n ? data[i] : 0;
      if (count) {
        if (c=='\n') ++counts.lines;
        bool space=c==' ' || (c>=9 && c<=13);
        if (!word && !space) ++counts.words;
        word=!space;
        continue;
      }
      if (n && !row.append(c)) return S_NOMEM;
      if (n && c!='\n') continue;
      ++counts.lines;
      const u32 end=row.used-(n ? 1u : 0u);
      if (contains(row.data,end,inputs.pattern,size,inputs.ignoreCase)!=inputs.invert) {
        ++selected;
        if (!inputs.count) {
          sourcePrefix(out,inputs,path);
          if (inputs.number) out.number(counts.lines,':');
          emit(row.data,row.used);
          // Keep the next source prefix on a separate line.
          if (!n && inputs.multiple()) out.send("\n",1);
          if (out.error) return out.error;
        }
      }
      row.used=0;
    }
    if (!n) break;
  }
  if (grep) {
    if (selected) result.matched=true;
    if (inputs.count) {
      sourcePrefix(out,inputs,path);
      out.number(selected,'\n');
    }
  } else {
    // Only a complete input contributes to the aggregate.
    result.total.add(counts);
    counts.print(out,inputs.columns,inputs.multiple() ? path : nullptr);
  }
  return out.error;
}
using Report=int (*)(const char*,int);
static int execute(const CommandView& cli,u32 input,Writer write=nullptr,const StreamInfo* info=nullptr,
                   Report report=nullptr,pavonis::Output* pending=nullptr) {
  filter_args::Inputs inputs{};
  if (!filter_args::parse(cli.argc,cli.argv,inputs) || inputs.command==filter_args::Kind::Tee) return Usage;
  StreamInfo queried{};
  if (!info) {
    int rc=QueryStreamInfo(cli.out,&queried);
    if (rc<0) return rc;
    info=&queried;
  }
  Output out{cli.out,write,info->type==STREAM_TERMINAL,pending};
  Result result{};
  bool failed=false;
  u32 i=inputs.first;
  do {
    const char* path=i<inputs.end ? cli.argv[i] : "-";
    if (inputs.recursive && !filter_args::stdinOperand(path)) {
      using namespace pavonis::walk;
      auto visit=[&](const Visit& v) {
        int error=v.error;
        if (v.event==Event::Entry) { error=consume(out,input,*info,inputs,v.path,result); }
        if (out.error) { return Action::Stop; }
        if (error) {
          failed=true;
          if (report && report(v.path,error)<0) { return Action::Stop; }
        }
        return Action::Continue;
      };
      int status=file_commands::walkTree(StartDirectory(),"",path,visit);
      if (out.error) { return out.error; }
      if (status) { failed=true; }
      continue;
    }
    int rc=inputs.command==filter_args::Kind::Stat ? statPath(out,path)
                                                  : consume(out,input,*info,inputs,path,result);
    if (out.error) return out.error;
    if (rc!=S_OK) {
      if (!report) return rc;
      int error=report(path,rc);
      if (error<0) return error;
      failed=true;
    }
  } while (++i<inputs.end);
  if (inputs.command==filter_args::Kind::Wc && inputs.multiple()) {
    result.total.print(out,inputs.columns,nullptr,true);
    if (out.error) return out.error;
  }
  if (failed) return inputs.command==filter_args::Kind::Grep ? 2 : 1;
  return inputs.pattern && !result.matched ? 1 : 0;
}
}
