#pragma once
#include "../platform/include/replacement.h"
#include "../platform/include/conditional_file.h"

namespace recall_store {
constexpr u32 Slots=64, DiskBytes=65536, Header=14;
constexpr char Path[]="home/user/.pvsh_history";
enum class Mode : u8 { Load, Merge, Enable, Disable, Clear };
static bool local,enabled,uncertain;
static u32 pending,generation;
static char disk[DiskBytes];
static LineEditor check;

inline void remember(const char* text,bool submitted) {
  if (!*text || *text==' ') { return; }
  if (history_total==~0u) { history_total=Slots+(history_total%Slots); }
  copy(history[history_total%Slots],text);
  ++history_total;
  if (history_count<Slots) { ++history_count; }
  if (submitted && enabled && pending<Slots) { ++pending; }
}
inline int decode(u32 used,bool& on,u32& epoch,bool load) {
  if (used<Header || disk[0]!='P' || disk[1]!='V' || disk[2]!='H' || disk[3]!='1' ||
      (disk[4]!='+' && disk[4]!='-') || disk[13]!='\n' || disk[used-1]!='\n') { return S_CORRUPT; }
  on=disk[4]=='+';
  if (!on && used!=Header) { return S_CORRUPT; }
  epoch=0;
  for (u32 i=5;i<13;++i) {
    char c=disk[i];
    if (c>='0' && c<='9') { epoch=epoch*16+c-'0'; }
    else if (c>='a' && c<='f') { epoch=epoch*16+c-'a'+10; }
    else { return S_CORRUPT; }
  }
  if (!epoch) { return S_CORRUPT; }
  // Validate the entire file before importing anything into the editor.
  for (u32 pass=0;pass<(load?2u:1u);++pass) {
    for (u32 i=Header;i<used;) {
      u32 begin=i;
      while (disk[i]!='\n') { ++i; }
      if (i-begin>=SHELL_LINE) { return S_CORRUPT; }
      line_set(&check,"");
      if (line_insert(&check,disk+begin,i-begin)<=0) { return S_CORRUPT; }
      if (pass) { remember(check.text,false); }
      ++i;
    }
  }
  return S_OK;
}
inline void append(u32& used,const char* text) {
  u32 bytes=strlen(text)+1;
  if (bytes>DiskBytes-used) {
    u32 cut=Header;
    do {
      while (disk[cut++]!='\n') {}
    } while (bytes>DiskBytes-used+cut-Header);
    for (u32 i=cut;i<used;++i) { disk[Header+i-cut]=disk[i]; }
    used-=cut-Header;
  }
  memcpy(disk+used,text,bytes);
  used+=bytes;
  disk[used-1]='\n';
}
inline int sync(Mode mode,bool& dirty) {
  const bool load=mode==Mode::Load;
  if (mode==Mode::Merge && !pending) { return S_OK; }
  if (!local || (!load && !writable)) { return S_DENIED; }
  if (uncertain) { return S_IO; }
  pavonis::file_v2::Conditional guard;
  int rc=guard.begin(homeDirectory);
  if (rc) { return rc; }
  int old=0;
  FileStatV2 previous{};
  rc=pavonis::replacement::observe(root,Path,old,previous);
  if (rc) { return rc; }
  bool on=false;
  u32 epoch=0,used=0;
  if (old) {
    if (previous.length>DiskBytes) { rc=S_LIMIT; }
    while (!rc && used<previous.length) {
      int n=FileReadAtV2(old,used,disk+used,(u32)previous.length-used);
      if (n<=0) { rc=n ? n : S_CHANGED; break; }
      used+=(u32)n;
    }
    FileStatV2 after{};
    if (!rc) { rc=FileGetStatV2(old,&after); }
    if (!rc && after.change!=previous.change) { rc=S_CHANGED; }
    if (!rc) { rc=decode(used,on,epoch,load); }
  }
  if (load || rc) {
    if (old) { Close(old); }
    if (!rc) { enabled=on; generation=epoch; }
    return rc;
  }
  // An off/clear barrier invalidates the older sessions' unsaved suffix.
  if (mode==Mode::Merge && (!on || generation!=epoch)) {
    if (old) { Close(old); }
    enabled=false; pending=0;
    return S_CHANGED;
  }
  if (mode==Mode::Enable && on && enabled && epoch==generation) {
    Close(old);
    return S_OK;
  }
  if (mode!=Mode::Merge) {
    if (epoch==~0u) { if (old) { Close(old); } return S_LIMIT; }
    ++epoch;
    if (mode==Mode::Disable || mode==Mode::Clear || !on) { used=Header; }
    if (mode!=Mode::Clear) { on=mode==Mode::Enable; }
    memcpy(disk,"PVH1",4);
    disk[4]=on?'+':'-';
    for (u32 i=0;i<8;++i) { disk[12-i]="0123456789abcdef"[(epoch>>(i*4))&15]; }
    disk[13]='\n';
  } else {
    for (u32 i=pending;i;--i) { append(used,history[(history_total-i)%Slots]); }
  }
  int stage=pavonis::replacement::stage(root,Path,old,previous);
  if (old) { Close(old); }
  if (stage<0) { return stage; }
  pavonis::file_v2::Client files(guard);
  for (u32 offset=0;offset<used;) {
    int n=files.write(stage,offset,disk+offset,used-offset);
    if (n<=0) { Close(stage); return n ? n : S_IO; }
    offset+=(u32)n;
  }
  CommitInfoV2 result{};
  rc=files.publish(stage,&result);
  Close(stage);
  if (result.published) {
    dirty=true;
    enabled=on; generation=epoch; pending=0;
    if (mode==Mode::Clear) { history_count=history_total=0; }
  } else if (!result.size && rc!=S_CHANGED) {
    uncertain=true;
  }
  return rc;
}
}
