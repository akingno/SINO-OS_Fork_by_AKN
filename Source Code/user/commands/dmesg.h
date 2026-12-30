#pragma once
#include "../platform/include/sdk.h"

static int dmesg(u32 argc,char** argv) {
  u32 lines=20;
  if (argc==2) {
    lines=0;
    for (const char* p=argv[1];*p;++p) {
      if (*p<'0' || *p>'9' || lines>(0xffffffffu-(u32)(*p-'0'))/10) {
        lines=0;
        break;
      }
      lines=lines*10+(*p-'0');
    }
  }
  if (argc>2 || !lines) { diagnostic("usage: dmesg [positive line count]"); return 2; }
  static char log[KERNEL_LOG_BYTES+1];
  int size=ReadKernelLog(log,KERNEL_LOG_BYTES);
  if (size<0) { diagnostic("dmesg: read failed"); return 1; }
  int start=size;
  if (start && log[start-1]=='\n') --start;
  while (start>0) {
    if (log[start-1]=='\n' && !--lines) break;
    --start;
  }
  // SYS_LOG accepts arbitrary bytes, including NUL and terminal controls.
  for (int i=start;i<size;++i) {
    u8 c=log[i];
    if ((c<32 && c!='\n' && c!='\t') || c==127) log[i]='.';
  }
  log[size]=0;
  if (put(log+start)<0) return 1;
  return size && log[size-1]!='\n' && put("\n")<0;
}
