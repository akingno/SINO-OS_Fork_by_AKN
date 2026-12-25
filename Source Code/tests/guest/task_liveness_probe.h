#include "file_fixture.h"
#ifndef SINO_TASK_LIVENESS_PROBE_H
#define SINO_TASK_LIVENESS_PROBE_H
namespace liveness {
static void liveRequire(bool ok, u32 line) { if (!ok) { char text[16]; number(line,text); Log("USER PROBE FAIL: task liveness line="); Log(text); Log("\n"); Exit(1); } }
#define require(ok) liveRequire((ok),__LINE__)
static u32 now() { return (u32)api(SYS_TICKS, 0, 0, 0); }
static volatile bool saving, done;
static volatile u32 longest, observations, progress[8];
static u8* payload;
static constexpr u32 PayloadBytes = 65536;
static int save(void*) { saving = true; require(TestSync() == 0); Log("AUDIT SAVE DONE\n"); return 0; }
static int monitor(void*) {
  u32 last = now();
  while (!done) { const u32 t = now(), gap = t-last; if (gap > longest) { longest=gap; } last=t; ++observations; Yield(0); }
  return 0;
}
static int churn(void* raw) {
  const u32 i = (u32)raw;
  while (!done) { const u32 p=AnonMap(4096); require(AnonMapStatus(p)==0); require(AnonUnmap((void*)p)==0); ++progress[i]; }
  return 0;
}
static void join(int tid) { ThreadResult out; require(tid>0 && sino::thread::join(tid,&out,2000)==0 && out.code==0); }
static int run(const char* mode) {
  if (!streq(mode,"/audit-fair")) {
    const u32 address = AnonMap(PayloadBytes); require(AnonMapStatus(address) == 0);
    payload = reinterpret_cast<u8*>(address);
  }
  if (streq(mode,"/audit-gate")) {
    const u32 p=AnonMap(8*1024*1024); require(AnonMapStatus(p)==0);
    for(u32 i=0;i<8*1024*1024;i+=4096) { *(volatile u8*)(p+i)=1; }
    require(TestWrite("/home/user/audit-gate",payload,8192)==0);
#ifdef SINO_EXT2_CANDIDATE
    Log("AUDIT SAVE READY\n");Yield(50);
#endif
    const int saver=sino::thread::create(save); require(saver>0);
    while(!saving) { Yield(0); } Yield(1);
    Log("AUDIT RANGE BEGIN\n"); require(AnonUnmap((void*)p)==0);
    join(saver); Log("AUDIT GATE DONE\n"); return 0;
  }
  if (streq(mode,"/audit-fair")) {
    int tids[8]; for(u32 i=0;i<8;++i) { tids[i]=sino::thread::create(churn,(void*)i); require(tids[i]>0); }
    const u32 begin=now(); u32 last=begin;
    while(now()-begin<450) { const u32 t=now(); const u32 gap=t-last; if(gap>longest)longest=gap; require(gap<=427); last=t; ++observations; Yield(0); }
    done=true; for(int tid:tids) { join(tid); }
    for(u32 n:progress) { require(n>3); }
    require(observations>20); char text[16]; number(longest,text); Log("AUDIT FAIR max ticks="); Log(text); Log("\n"); Log("AUDIT FAIR DONE\n"); return 0;
  }
  if (streq(mode,"/audit-bulk")) {
#ifdef SINO_EXT2_CANDIDATE
    int watcher=sino::thread::create(monitor);require(watcher>0);Yield(1);
#endif
    for(u32 i=0;i<32;++i) { char name[48]; copy(name,"/home/user/audit-large-"); number(i,name+strlen(name)); require(TestWrite(name,payload,PayloadBytes)==0); }
#ifndef SINO_EXT2_CANDIDATE
    int watcher=sino::thread::create(monitor); require(watcher>0); Yield(1);
#endif
    require(TestSync()==0); done=true; join(watcher);
    require(observations>5 && longest<=40);
    for(u32 i=0;i<32;++i) { char name[48]; copy(name,"/home/user/audit-large-"); number(i,name+strlen(name)); require(TestRemove(name,0)==0); }
    require(TestSync()==0); Log("AUDIT BULK DONE\n"); return 0;
  }
  require(false); return 1;
}
}
#undef require
#endif

