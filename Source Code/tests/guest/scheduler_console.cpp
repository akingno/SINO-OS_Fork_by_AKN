#include "stream.h"
// Only installed into a private test boot image as gcmd.xqtb by the console specialty.
// Never packaged in a normal or release image.
static CliInfo cli;
static int worker(void*) { for (;;) { __asm__ volatile("" ::: "memory"); } }
int main() {
  if(QueryCliInfo(&cli)!=S_OK || TerminalMode(TerminalCurrent(),TERM_ECHO|TERM_PROCESSED)!=S_OK) { return 1; }
  for(u32 i=0;i<63;++i) if(pavonis::thread::create(worker,nullptr,ThreadCreateFlags::Detached)<0) { return 2; }
  u32 written;
  if(StreamWriteAllFor(cli.out,"LOAD READY\n",11,1000,&written)!=S_OK) { return 3; }
  for(;;) { u8 byte; if(StreamReadBlocking(cli.in,&byte,1,0)!=1) { return 4; } }
}
