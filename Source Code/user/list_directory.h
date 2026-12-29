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
  char name[4*FILE_V2_NAME_MAX+1];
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

inline int list(const CommandView& cli,int root,Report report) {
  Options opts;
  if (!parse(cli.argc,cli.argv,opts)) return S_INVALID;
  Handle dir(OpenAtV2(root,opts.path<cli.argc?cli.argv[opts.path]:".",
                      FS_READ|FS_ENUM|FS_LOOKUP,OPEN_DIRECTORY));
  if (dir.value<0) return dir.value;
  Table table;
  if (opts.size) {
    int rc=table.init();
    if (rc<0) return rc;
  }
  bool failed=false;
  auto* buffer=file_commands::buffer;
  DirPageV2 page{sizeof(page),DIRECTORY_V2_VERSION};
  page.buffer=(u32)buffer;
  page.capacity=4096;
  do {
    u64 cursor=page.cursor;
    int rc=DirectoryReadV2(dir.value,&page);
    if (rc<0) return rc;
    pavonis::directory_v2::Iterator entries;
    rc=entries.reset(page,buffer,4096,cursor);
    if (rc<0) return rc;
    pavonis::directory_v2::EntryView entry{};
    while (entries.next(entry)) {
      if (!opts.all && entry.name[0]=='.') continue;
      Item item{0,entry.name,0,entry.name_bytes,entry.kind==DirectoryKindV2::Directory};
      if (opts.longForm || opts.size || entry.kind==DirectoryKindV2::Unknown) inspect(dir.value,item);
      if (item.error) failed=true;
      if (opts.size) {
        if (!table.add(item)) return Full;
      } else {
        rc=emit(item,opts,report);
        if (rc<0) return rc;
      }
    }
    if (entries.status()<0) return entries.status();
  } while (!page.done);
  if (opts.size) {
    table.sort(opts.reverse);
    for (u32 i=0;i<table.count;++i) {
      int rc=emit(table.rows[i],opts,report);
      if (rc<0) return rc;
    }
  }
  return failed ? file_commands::Partial : S_OK;
}
}
