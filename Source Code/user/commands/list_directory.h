#pragma once
#include "ls_options.h"

namespace listing {
using file_commands::Handle;
using file_commands::Report;
constexpr int Full=3;
constexpr u32 Budget=1024*1024;

struct Item {
  u64 length;
  const char* name;
  int error;
  u16 bytes;
  bool directory;
};

inline void inspect(int dir,Item& item) {
  Handle file(OpenAtV2(dir,item.name,FS_READ,item.directory?OPEN_DIRECTORY:0));
  if (file.value==S_ISDIR) file.value=OpenAtV2(dir,item.name,FS_READ,OPEN_DIRECTORY);
  FileStatV2 st{};
  item.error=file.value<0 ? file.value : FileGetStatV2(file.value,&st);
  if (!item.error) {
    item.length=st.length;
    item.directory=st.kind==FILE_DIRECTORY;
  }
}

inline bool before(const Item& a,const Item& b,bool reverse) {
  if (!!a.error!=!!b.error) return !a.error;
  if (a.length!=b.length) return reverse ? a.length<b.length : a.length>b.length;
  const auto* x=(const u8*)a.name;
  const auto* y=(const u8*)b.name;
  while (*x && *x==*y) { ++x; ++y; }
  return reverse ? *x>*y : *x<*y;
}

// Items grow from the front, copied NUL-terminated names from the back.
// In-place heapsort needs no additional array or recursion.
struct Table {
  Item* rows=nullptr;
  u32 count=0, remaining=Budget;
  ~Table() { if (rows) AnonUnmap(rows); }
  int init() {
#ifdef PAVONIS_SHELL_BRIDGE
    if (getenv("PAVONIS_TEST_LS_SMALL")) remaining=4096;
#endif
    u32 address=AnonMap(remaining);
    int rc=AnonMapStatus(address);
    if (rc==S_OK) rows=(Item*)address;
    return rc;
  }
  bool add(Item item) {
    u32 bytes=item.bytes+1;
    if (remaining<sizeof(Item)+bytes) return false;
    remaining-=sizeof(Item)+bytes;
    char* name=(char*)(rows+count+1)+remaining;
    memcpy(name,item.name,bytes);
    item.name=name;
    rows[count++]=item;
    return true;
  }
  void swap(u32 a,u32 b) {
    Item tmp=rows[a]; rows[a]=rows[b]; rows[b]=tmp;
  }
  void sift(u32 i,u32 end,bool reverse) {
    while (2*i+1<end) {
      u32 child=2*i+1;
      if (child+1<end && before(rows[child],rows[child+1],reverse)) ++child;
      if (!before(rows[i],rows[child],reverse)) break;
      swap(i,child);
      i=child;
    }
  }
  void sort(bool reverse) {
    for (u32 i=count/2;i;--i) sift(i-1,count,reverse);
    for (u32 end=count;end>1;--end) {
      swap(0,end-1);
      sift(0,end-1,reverse);
    }
  }
};

inline void format(u64 bytes,bool human,char* text) {
  if (!human) { process_number(bytes,text); return; }
  const char* units[]={"B","KiB","MiB","GiB","TiB","PiB","EiB"};
  Size value=scaled(bytes);
  process_number(value.whole,text);
  text+=strlen(text);
  if (value.unit) {
    *text++='.';
    *text++=(char)('0'+value.tenth);
  }
  const char* unit=units[value.unit];
  memcpy(text,unit,strlen(unit)+1);
}

inline int emit(const Item& item,const Options& opts,Report report) {
  static char name[4*FILE_V2_PATH_BYTES];
  pavonis::directory_v2::EntryView entry{};
  entry.name=item.name;
  entry.name_bytes=item.bytes;
  int rc=pavonis::fs_client::display_name(entry,name,sizeof(name));
  if (rc<0) return rc;
  if (item.error && report) report(name,item.error);
  if (opts.longForm) {
    char text[21];
    if (item.error) number(0u-(u32)item.error,text);
    else format(item.length,opts.human,text);
    if (put(item.error?"? error -":item.directory?"d ":"f ")<0 || put(text)<0 || put(" ")<0)
      return S_IO;
  }
  if (put(name)<0 || (item.directory && put("/")<0) || put("\n")<0) return S_IO;
  return S_OK;
}

inline int one(int root,const char* path,const char* spelling,const Options& opts,Report report) {
  Handle dir(OpenAtV2(root,path,FS_READ|FS_ENUM|FS_LOOKUP,OPEN_DIRECTORY));
  if (dir.value==S_NOTDIR) {
    Item item{0,path,0,(u16)strlen(spelling),false};
    inspect(root,item);
    if (item.error) { return item.error; }
    item.name=spelling;
    return emit(item,opts,report);
  }
  if (dir.value<0) { return dir.value; }
  Table table;
  if (opts.size) {
    int rc=table.init();
    if (rc<0) return rc;
  }
  bool failed=false;
  auto* buffer=file_commands::buffer;
  pavonis::file_v2::NativeTransport transport;
  pavonis::file_v2::Client client(transport);
  pavonis::directory_v2::Reader reader;
  for (;;) {
    pavonis::directory_v2::EntryView entry{};
    bool present;
    int rc=reader.next(client,dir.value,buffer,4096,entry,present);
    if (rc) { return rc; }
    if (!present) { break; }
    if (!opts.all && entry.name[0]=='.') { continue; }
    Item item{0,entry.name,0,entry.name_bytes,entry.kind==DirectoryKindV2::Directory};
    if (opts.longForm || opts.size || entry.kind==DirectoryKindV2::Unknown) { inspect(dir.value,item); }
    if (item.error) { failed=true; }
    if (opts.size) {
      if (!table.add(item)) { return Full; }
    } else {
      rc=emit(item,opts,report);
      if (rc<0) { return rc; }
    }
  }
  if (opts.size) {
    table.sort(opts.reverse);
    for (u32 i=0;i<table.count;++i) {
      int rc=emit(table.rows[i],opts,report);
      if (rc<0) return rc;
    }
  }
  return failed ? file_commands::Partial : S_OK;
}
inline int list(const CommandView& cli,int root,Report report) {
  const bool base=cli.argc>=3 && streq(cli.argv[1],"--cwd");
  Options opts;
  if (!parse(cli.argc,cli.argv,opts,base?3:1)) { return S_INVALID; }
  bool failed=false;
  u32 i=opts.path;
  do {
    const char* name=i<cli.argc ? cli.argv[i] : ".";
    auto* path=file_commands::target;
    int rc=file_commands::resolve(base?cli.argv[2]:"",name,path);
    if (!rc && opts.recursive) {
      using namespace pavonis::walk;
      int fatal=S_OK;
      auto visit=[&](const Visit& v) {
        if (v.event==Event::Error) {
          if (report) { report(v.path,v.error); }
          failed=true;
        } else if (v.event==Event::Enter || (v.event==Event::Entry && !v.depth)) {
          if (v.depth && !opts.all && v.name[0]=='.') { return Action::Prune; }
          if (v.event==Event::Enter && (put(v.depth?file_commands::displayPath(v.path,name,base?cli.argv[2]:""):name)<0 || put(":\n")<0)) {
            fatal=S_IO;
            return Action::Stop;
          }
          int status=one(root,v.path,v.depth?v.path:name,opts,report);
          if (status==Full || status==S_IO || status==S_CLOSED) {
            fatal=status;
            return Action::Stop;
          }
          if (status<0 && report) { report(v.path,status); }
          failed|=status!=S_OK;
        }
        return Action::Continue;
      };
      rc=file_commands::walkTree(root,"",path,visit);
      if (fatal) { return fatal; }
      if (rc) { failed=true; continue; }
    } else if (!rc) { rc=one(root,path,name,opts,report); }
    if (rc==Full || rc==S_IO || rc==S_CLOSED) { return rc; }
    if (rc<0 && opts.path+1>=cli.argc) { return rc; }
    if (rc<0 && report) { report(name,rc); }
    failed|=rc!=S_OK;
  } while (++i<cli.argc);
  return failed ? file_commands::Partial : S_OK;
}
}
