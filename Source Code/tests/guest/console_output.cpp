// Private gcmd replacement, never installed in a production image.
#include "stream.h"
int main() {
  CliInfo info{}; char* argv[32 + 1];
  if(CliArguments(&info,argv,32 + 1)<0) return 1;
  u32 written;
  if (info.argc==1) {
    Log("JOB HOLD\n");
    for (;;) { Yield(50); Log("JOB ALIVE\n"); }
  }
  if (info.argc>1 && (streq(argv[1],"pressure") || streq(argv[1],"resident"))) {
    // A distinct requester makes the kernel choose between two live jobs.
    const bool resident=streq(argv[1],"resident");
    const u32 bytes=(resident?256u:820u)*1024*1024;
    const u32 base=AnonMap(bytes);
    if (AnonMapStatus(base)!=S_OK) return 10;
    for (u32 offset=0;offset<bytes;offset+=4096) *reinterpret_cast<volatile u8*>(base+offset)=1;
    if (!resident) { Log("JOB PRESSURE OK\n"); return 0; }
    Log("JOB RESIDENT\n");
    for (;;) Yield(50);
  }
  if(info.argc>1 && streq(argv[1],"noise")) {
    Yield(60);
    for (;;) {
      if (StreamWriteAllFor(info.out,"background row\n",15,500,&written)) return 8;
      Yield(1);
    }
  }
  if(info.argc>1 && streq(argv[1],"oom")) {
    const u32 bytes=1300u*1024*1024;
    const u32 base=AnonMap(bytes);
    if(AnonMapStatus(base)!=S_OK) return 10;
    for(u32 offset=0;offset<bytes;offset+=4096) *reinterpret_cast<volatile u8*>(base+offset)=1;
    Log("CONSOLE OOM UNEXPECTED SUCCESS\n"); return 11;
  }
  if(info.argc>1 && streq(argv[1],"bulk")) {
    const u32 begin=StreamTicks();
    for(u32 i=0;i<300;++i) {
      if(StreamWriteAllFor(info.out,"output row\n",11,500,&written)!=S_OK) return 2;
    }
    if(StreamTicks()-begin>40) { Log("CONSOLE BULK FAIL\n"); return 3; }
    Log("CONSOLE BULK PASS\n");
    return StreamWriteAllFor(info.out,"OUTPUT DONE\n",12,500,&written)==S_OK?0:4;
  }
  if(StreamWriteAllFor(info.out,"INPUT READY\n",12,500,&written)!=S_OK) return 5;
  char line[1024];
  const int n=StreamReadBlocking(info.in,line,sizeof(line),0);
  if(n!=(int)sizeof(line) || line[sizeof(line)-1]!='\n') return 6;
  return StreamWriteAllFor(info.out,"LINE PASS\n",10,500,&written)==S_OK?0:7;
}
