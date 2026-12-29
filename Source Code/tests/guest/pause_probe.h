#pragma once
namespace pauseprobe {
using jobprobe::require;
static bool matches(const char* arg) {
  const char* prefix="/pause-";
  while (*prefix) if (*prefix++!=*arg++) return false;
  return true;
}
static PipePair pipe;
static volatile bool finish;
static int compute(void*) {
  u32 begin=StreamTicks();
  while (!finish) {
    if (StreamTicks()-begin>30) { Log("PAUSE compute returned\n"); break; }
  }
  return 0;
}
static int reader(void*) {
  char byte;
  require(StreamReadBlocking(pipe.read,&byte,1,40)==S_TIMEOUT,"pipe deadline");
  Log("PAUSE reader returned\n");
  return 0;
}
static int born(void*) { Log("PAUSE born thread\n"); return 0; }
static int run(const char* mode) {
  if (streq(mode,"/pause-child")) { Log("PAUSE born process\n"); return 0; }
  if (streq(mode,"/pause-birth")) {
    require(!api(SYS_TICKS,0x919,0,0),"arm thread publication");
    int tid=pavonis::thread::create(born);
    liveness::join(tid);
    require(!api(SYS_TICKS,0x919,0,0),"arm process publication");
    int h=TestSpawn("/boot/probe.xqtb","/pause-child");
    require(h>0 && !jobprobe::done(h).code,"child completes");
  } else if (streq(mode,"/pause-io")) {
    int dir=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);
    int h=OpenAtV2(dir,"pause-file",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
    require(h>0,"private file");
    Log("PAUSE IO READY\n");
    require(FileWriteAtV2(h,0,"saved",5)==5,"write result");
    require(!Close(h) && !Close(dir),"close");
  } else if (streq(mode,"/pause-range")) {
    u32 p=AnonMap(8*1024*1024);
    require(!AnonMapStatus(p),"map");
    for(u32 i=0;i<8*1024*1024;i+=4096) *(volatile u8*)(p+i)=1;
    require(!AnonUnmap((void*)p),"range complete");
  } else if (streq(mode,"/pause-time")) {
    Log("PAUSE timer ready\n");
    const u32 begin=StreamTicks();
    Yield(60);
    require(StreamTicks()-begin>=60,"sleep elapsed");
  } else {
    require(!PipeCreate(32,&pipe),"pipe");
    int worker=pavonis::thread::create(compute), waiter=pavonis::thread::create(reader);
    require(worker>0 && waiter>0,"threads");
    Yield(2);
    Log("PAUSE mixed ready\n");
    Yield(50);
    finish=true;
    liveness::join(worker); liveness::join(waiter);
    require(!Close(pipe.read) && !Close(pipe.write),"pipe cleanup");
  }
  Log("PAUSE done\n"); return 0;
}
}
