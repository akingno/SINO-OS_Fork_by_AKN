// Private gcmd replacement, never installed in a production image.
#include "stream.h"
#include "read_load.h"
int main() {
  CliInfo info{}; char* argv[32 + 1];
  if(CliArguments(&info,argv,32 + 1)<0) return 1;
  u32 written;
  if (info.argc==2 && TerminalCurrent()>0) {
    static u8 bytes[4096];
    const char* mode=argv[1];
    const int load=read_load::load(mode,info.in);
    if (load>=0) { return load; }
    if (streq(mode,"paint")) {
      StreamInfo out{};
      if (QueryStreamInfo(info.out,&out)<0 || out.type!=STREAM_TERMINAL) return 1;
      const char first[]="\033[?25l\033[2";
      const char rest[]="J\033[3;5H\033[31mA\033[92mB\033[0mC\033[34;41mD\033[30;40mE"
                        "\033[0m\033[5;1H\033[?25h";
      if (StreamWriteAll(info.out,first,sizeof(first)-1)<0) return 1;
      Yield(10);
      return StreamWriteAll(info.out,rest,sizeof(rest)-1)<0 ? 1 : 0;
    }
    if (streq(mode,"notify")) {
      // Leave time for the PS/2 driver to place the caret inside a draft.
      Yield(350);
      return StreamWriteAll(info.out,"utf8:\xe4\xbd\xa0!\n",10)<0 ? 1 : 0;
    }
    if (streq(mode,"negative")) return -7;
    if (streq(mode,"cancelcode")) return 130;
    if (streq(mode,"stopcode")) return 148;
    if (streq(mode,"linger")) {
      // The last stage is the sole reader. Its exit closes the pipe.
      int rc;
      do { rc=StreamWriteAll(info.out,bytes,sizeof(bytes)); } while (!rc);
      if (rc!=S_CLOSED) return 9;
      Log("LIST READER GONE\n");
      for (;;) Yield(25);
    }
    if (streq(mode,"write")) {
      if (StreamWriteAll(info.out,"confirmed\n",10)<0) return 6;
      Log("JOB WRITE CONFIRMED\n");
      for (;;) { Yield(25); Log("JOB WRITER LIVE\n"); }
    }
    if (streq(mode,"send")) {
      for (u32 block=0;block<256;++block) {
        for (u32 i=0;i<sizeof(bytes);++i) bytes[i]=(u8)(block+i*37+11);
        int rc=StreamWriteAll(info.out,bytes,sizeof(bytes));
        if (rc==S_CLOSED) { Log("PIPE EARLY CLOSE\n"); return 1; }
        if (rc<0) return 2;
      }
      return 0;
    }
    if (streq(mode,"slow")) {
      Yield(410);
      u32 total=0;
      for (;;) {
        int n=StreamReadBlocking(info.in,bytes,sizeof(bytes),0);
        if (n<0) return 3;
        if (!n) break;
        for (int i=0;i<n;++i) {
          if (bytes[i]!=(u8)(total/sizeof(bytes)+total*37+11)) return 4;
          ++total;
        }
      }
      if (total!=1048576) return 5;
      Log("PIPE SLOW OK\n");
      return 0;
    }
    if (streq(mode,"mark")) { Log("PIPE MARK RAN\n"); return 0; }
    if (streq(mode,"seven")) return 7;
  }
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
