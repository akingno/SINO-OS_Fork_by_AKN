#pragma once
#include "replacement.h"
namespace read_load {
static u8 buffer[65536];
static int fail() {
  Log("USER PROBE FAIL read load\n");
  return 1;
}
static bool version(int h,char expected) {
  char ch=0;
  return h>0 && FileReadAtV2(h,0,&ch,1)==1 && ch==expected;
}
static int replace() {
  int old=0;
  FileStatV2 stat{};
  if (pavonis::replacement::observe(FS_AT_CWD,"version",old,stat) || !version(old,'A')) { return fail(); }
  const int stage=pavonis::replacement::stage(FS_AT_CWD,"version",old,stat);
  CommitInfoV2 result{};
  if (stage<=0 || FileWriteAtV2(stage,0,"B",1)!=1 || FilePublishV2(stage,&result) ||
      !result.published || !version(old,'A') || Close(stage) || Close(old)) { return fail(); }
  Log("RP PUBLISHED\n");
  return 0;
}
static int watch() {
  const int old=Open("version",FS_READ);
  if (!version(old,'A')) { return fail(); }
  Log("RP PINNED\n");
  const u32 start=StreamTicks();
  int fresh=0;
  while (StreamTicks()-start<1500) {
    const int h=Open("version",FS_READ);
    if (fresh && h==S_NOTFOUND) {
      if (!version(old,'A') || !version(fresh,'B') || Close(fresh) || Close(old)) { return fail(); }
      Log("RP UNLINKED\n");
      return 0;
    }
    if (h<=0 || !version(old,'A')) { return fail(); }
    if (!fresh && version(h,'B')) {
      fresh=h;
      Log("RP REOPENED\n");
    } else if (!version(h,fresh ? 'B' : 'A') || Close(h)) { return fail(); }
    Yield(2);
  }
  return fail();
}
static int load(const char* mode,int input) {
  if (streq(mode,"replace")) { return replace(); }
  if (streq(mode,"watch")) { return watch(); }
  if (streq(mode,"park")) {
    if (StreamReadBlocking(input,buffer,1,0)!=1 || buffer[0]!=11) { return fail(); }
    Log("RP PARKED\n");
    for (;;) { Yield(100); }
  }
  const bool scan=streq(mode,"scan"),writer=streq(mode,"writer");
  if (!scan && !writer && !streq(mode,"cpu")) { return -1; }
  int file=0;
  if (scan || writer) {
    file=scan ? Open("rows",FS_READ) : Open("journal",FS_WRITE,OPEN_CREATE|OPEN_TRUNCATE);
    if (file<=0) { return fail(); }
  }
  volatile u32 state=17;
  u32 last=StreamTicks(),progress=0;
  for (;;) {
    if (scan) {
      if (FileReadAtV2(file,(progress%16)*sizeof(buffer),buffer,sizeof(buffer))!=(int)sizeof(buffer) ||
          buffer[sizeof(buffer)-1]!='\n') { return fail(); }
    } else if (writer) {
      if (FileAppendV2(file,"log line\n",9)!=9) { return fail(); }
    } else {
      for (u32 i=0;i<65536;++i) { state=state*1664525u+1013904223u; }
    }
    ++progress;
    if (StreamTicks()-last>=10) {
      last=StreamTicks();
      char line[32]="RP PROGRESS ";
      for (u32 i=0;i<8;++i) { line[12+i]="0123456789abcdef"[(progress>>(28-i*4))&15]; }
      line[20]='\n';
      Log(line);
    }
  }
}
}
