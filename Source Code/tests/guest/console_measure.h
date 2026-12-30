#pragma once
// Only the private conaudit binary includes this observer. It never reads VRAM.
#include "../../src32/console_region.h"
namespace read_profile {
static bool enabled,active,commit;
static u64 begin,first,cancel,preview;
static u32 bytes,hash,regions,frames,changed,lines,minimumFree,startFree,lastCursor;
static u16 shadow[TerminalMaxRows*TerminalMaxColumns];
static u32 columns,rows;
static u64 clock() {
  u32 lo,hi;
  __asm__ volatile("xorl %%eax,%%eax; cpuid; rdtsc":"=a"(lo),"=d"(hi)::"ebx","ecx","memory");
  return (u64(hi)<<32)|lo;
}
static u32 available() {
  SystemSnapshot s{};
  if (QuerySystemSnapshot(&s)!=S_OK) { Exit(90); }
  return s.low_free+s.high_free;
}
template<class... Args>
static void record(const char* label,Args... fields) {
  char line[512];
  char* p=line;
  while (*label) { *p++=*label++; }
  const u64 values[]={u64(fields)...};
  for (u64 n:values) {
    *p++=' ';
    for (int shift=60;shift>=0;shift-=4) { *p++="0123456789abcdef"[(n>>shift)&15]; }
  }
  *p++='\n'; *p=0;
  Log(line);
}
static int key(int code) {
  if (!enabled && code==25) {
    ConsoleView view{};
    if (ConsoleQuery(view)<0) { Exit(91); }
    columns=view.columns; rows=view.rows;
    lastCursor=ConsoleHidden;
    enabled=true;
    const u32 tick=api(SYS_TICKS,0,0,0);
    const u64 start=clock();
    Yield(50);
    const u64 elapsed=clock()-start;
    record("RP READY",columns,rows,elapsed,(u32)api(SYS_TICKS,0,0,0)-tick);
    return 0;
  }
  if (enabled && active && code==3) { cancel=clock(); }
  if (enabled && !active && code>=32 && code<127) { preview=clock(); }
  return code;
}
static int submit(const ConsoleRegion& r) {
  const int rc=ConsoleSubmit(r);
  if (!enabled || rc!=S_OK) { return rc; }
  ++regions;
  const auto* src=reinterpret_cast<const TerminalCell*>(r.address);
  for (u32 y=0;y<r.height;++y) {
    for (u32 x=0;x<r.width;++x) {
      auto& cell=shadow[(r.y+y)*columns+r.x+x];
      const auto next=display::vga(src[y*r.stride+x]);
      if (next!=cell) { cell=next; ++changed; }
    }
  }
  if (r.final) {
    ++frames;
    if (r.cursor!=lastCursor) {
      changed+=(lastCursor!=ConsoleHidden)+(r.cursor!=ConsoleHidden);
      lastCursor=r.cursor;
    }
  }
  return rc;
}
static void observe(u32 op,void* data,int rc) {
  if (!enabled) { return; }
  if (op==TERM_EDIT_VIEW && !rc) {
    commit=static_cast<TerminalEdit*>(data)->action==1;
  }
  if (active && op==TERM_DRAIN && rc>0) {
    if (!first) { first=clock(); }
    const auto* p=static_cast<const u8*>(data);
    for (int i=0;i<rc;++i) {
      hash=(hash^p[i])*16777619u;
      if (p[i]=='\n') { ++lines; }
    }
    bytes+=(u32)rc;
  }
  if (active && (op==TERM_DRAIN || op==TERM_EDIT_VIEW)) {
    const auto n=available();
    if (n<minimumFree) { minimumFree=n; }
  }
  if (op!=TERM_EDIT_ACK || rc) { return; }
  const u64 now=clock();
  if (commit) {
    active=true; begin=now; first=cancel=0;
    bytes=regions=frames=changed=lines=0; hash=2166136261u;
    minimumFree=startFree=available();
  } else if (active) {
    active=false;
    record("RP END",now-begin,first ? first-begin : 0,cancel ? now-cancel : 0,
           bytes,hash,lines,regions,frames,changed,startFree,minimumFree,available());
  } else if (preview) {
    record("RP KEY",now-preview);
  }
  preview=0;
}
}
