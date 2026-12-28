#pragma once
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
static int execute(const CommandView& cli,u32 input,Writer write=nullptr,const StreamInfo* info=nullptr) {
  const bool grep=streq(cli.argv[0],"grep"), count=streq(cli.argv[0],"wc");
  const u32 index=grep ? 2 : 1;
  if (cli.argc<index || cli.argc>index+1) return 2;
  const bool fromFile=cli.argc>index;
  file_commands::Handle file(fromFile ? OpenAtV2(StartDirectory(),cli.argv[index],FS_READ) : 0);
  if (file.value<0) return file.value;
  StreamInfo queried{};
  if (!info) {
    int rc=QueryStreamInfo(cli.out,&queried);
    if (rc<0) return rc;
    info=&queried;
  }
  const auto& outputInfo=*info;
  if (!count && outputInfo.type==STREAM_FILE) {
    u64 mount,key,length;
    if (fromFile) {
      FileStatV2 st{};
      int rc=FileGetStatV2(file.value,&st);
      if (rc<0) return rc;
      mount=st.mount_id; key=st.object_key; length=st.length;
    } else {
      StreamInfo st{};
      int rc=QueryStreamInfo(input,&st);
      if (rc<0) return rc;
      mount=st.mount_id; key=st.object_key; length=st.length;
    }
    if (length && mount==outputInfo.mount_id && key==outputInfo.object_key) {
      return SameFile;
    }
  }
  const bool terminal=outputInfo.type==STREAM_TERMINAL;
  const char* pattern=grep ? cli.argv[1] : "";
  const u32 size=strlen(pattern);
  Line row{};
  bool word=false, matched=false;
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
      int rc=output(cli.out,write,terminal,data,n);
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
        int rc=output(cli.out,write,terminal,row.data,row.used);
        if (rc<0) return rc;
        matched=true;
        break;
      }
      row.used=0;
    }
    if (!n) break;
  }
  if (grep) return matched ? 0 : 1;
  char text[21];
  process_number(lines,text); put(text); put(" ");
  process_number(words,text); put(text); put(" ");
  process_number(bytes,text); put(text); return put("\n");
}
}
