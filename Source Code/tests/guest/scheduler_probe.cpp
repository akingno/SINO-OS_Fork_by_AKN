#include "sdk.h"
#include "scheduler_probe.h"

namespace schedulerprobe {
namespace {
PipePair pipe;
volatile u32 started[2], finished[2];
u8 received[2];

u32 now() { return (u32)api(SYS_TICKS, 0, 0, 0); }

void require(bool ok, const char* label) {
  if (!ok) {
    Log("USER PROBE FAIL: scheduler ");
    Log(label);
    Log("\n");
    Exit(1);
  }
}

int reader(u32 index) {
  started[index] = 1;
  int result = StreamReadBlocking((int)pipe.read, &received[index], 1, 100);
  require(result == 1, "blocking reader result");
  finished[index] = 1;
  return S_OK;
}
int firstReader(void*) { return reader(0); }
int secondReader(void*) { return reader(1); }

void waitFor(bool starting, u32 count) {
  const u32 begin = now();
  while ((starting ? started[0] + started[1] : finished[0] + finished[1]) < count) {
    require(now() - begin < 100, "worker progress");
    Yield(0);
  }
}
}

volatile bool loadStop, signalRequested;
volatile u32 signaledAt;
int loadEvent;
int compute(void* arg) { while (!loadStop) { if(arg && signalRequested) { signalRequested=false; signaledAt=now(); pavonis::event::set(loadEvent,true); } __asm__ volatile("" ::: "memory"); } return 0; }
void number(u32 value) { char b[12]; u32 n=0; do { b[n++]=char('0'+value%10); value/=10; } while(value); while(n) { char c[2]={b[--n],0}; Log(c); } }
void measure() {
  const u32 counts[]={1,8,63}; for (u32 count : counts) {
    loadStop=false; signalRequested=false; loadEvent=pavonis::event::create(); require(loadEvent>0,"load event"); int tids[63];
    for(u32 i=0;i<count;++i) { tids[i]=pavonis::thread::create(compute,(void*)(i==0 ? 1u : 0u)); require(tids[i]>0,"load create"); }
    u32 worst=0;
    for(u32 sample=0;sample<4;++sample) {
      pavonis::event::set(loadEvent,false); signalRequested=true;
      require(pavonis::event::wait(loadEvent,1000)==S_OK,"load wake");
      const u32 delay=now()-signaledAt; if(delay>worst) worst=delay;
    }
    if(count==63) {
      Log("SCHED cold ticks="); number(worst); Log("\n");
      Yield(650); worst=0; u32 total=0;
      constexpr u32 Samples=16;
      for(u32 sample=0;sample<Samples;++sample) {
        Yield(17+sample%7); // Spread samples across scheduling and boost phases.
        pavonis::event::set(loadEvent,false); signalRequested=true;
        require(pavonis::event::wait(loadEvent,1000)==S_OK,"settled wake");
        const u32 delay=now()-signaledAt; total+=delay; if(delay>worst) worst=delay;
      }
      Log("SCHED EVENT samples="); number(Samples); Log(" total="); number(total); Log(" max="); number(worst); Log("\n");
      require(total<=Samples*5 && worst<=130,"sampled event latency distribution");
      u32 timerTotal=0,timerWorst=0;
      for(u32 sample=0;sample<Samples;++sample) {
        const u32 delay=3+sample%11, begin=now(); Yield(delay);
        const u32 late=now()-begin-delay; timerTotal+=late; if(late>timerWorst) timerWorst=late;
      }
      Log("SCHED TIMER samples="); number(Samples); Log(" total="); number(timerTotal); Log(" max="); number(timerWorst); Log("\n");
      require(timerTotal<=Samples*5 && timerWorst<=130,"sampled timer latency distribution");
    }
    loadStop=true;
    for(u32 i=0;i<count;++i) { ThreadResult code; require(pavonis::thread::join(tids[i],&code,1000)==S_OK,"load join"); }
    Close(loadEvent); Log("SCHED LATENCY workers="); number(count); Log(" ticks="); number(worst); Log("\n");
  }
}
int irq() {
  const u32 begin=now();
  require(api(SYS_TICKS, 0x912, 0, 0) >= 0 && now()-begin>=3, "IRQ advances inside syscall");
  Log("SCHED IRQ PASS\n"); return 0;
}
int run() {
  require(PipeCreate(2, &pipe) == S_OK, "pipe create");
  require(pavonis::thread::create(firstReader, nullptr, ThreadCreateFlags::Detached) > 0 &&
          pavonis::thread::create(secondReader, nullptr, ThreadCreateFlags::Detached) > 0,
          "reader threads");
  waitFor(true, 2);
  // 故意让当前线程抢走通知后的数据，覆盖重试 S_AGAIN 和原期限保留。
  require(StreamWrite((int)pipe.write, "x", 1) == 1, "stale notification byte");
  u8 stolen;
  require(StreamRead((int)pipe.read, &stolen, 1) == 1 && stolen == 'x', "consume before retry");
  Yield(0);
  // 一次提供两个字节，只通知一个读者；成功后交接剩余字节，不依赖新写入。
  require(StreamWrite((int)pipe.write, "ab", 2) == 2, "handoff bytes");
  waitFor(false, 2);
  require((received[0] == 'a' && received[1] == 'b') ||
          (received[0] == 'b' && received[1] == 'a'), "exact once bytes");
  require(Close((int)pipe.read) == S_OK && Close((int)pipe.write) == S_OK,
          "pipe close");

  bool sameTick = false;
  for (u32 i = 0; i < 96; i++) {
    const u32 tick = now();
    Yield(0);
    sameTick = sameTick || now() == tick;
  }
  require(sameTick, "yield zero should not require a timer IRQ");
  const u32 begin = now();
  Yield(5);
  require(now() - begin >= 5, "finite yield not early");
  Log("SCHEDULER PROBE PASS: yield blocking retry deadlines\n");
  return 0;
}
}
