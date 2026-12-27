#ifndef SINO_STACK_MEMORY_PROBE_H
#define SINO_STACK_MEMORY_PROBE_H
namespace stackmemory {
static void require(bool ok) { if (!ok) { Log("USER PROBE FAIL: stack memory\n"); Exit(1); } }
static int inspect(u32 kind) { return api(SYS_TICKS, kind, 0, 0); }
static void pressure(bool low) {
  const u32 begin = (u32)api(SYS_TICKS,0,0,0);
  while ((inspect(0x915) != 0) != low) {
    require((u32)api(SYS_TICKS,0,0,0)-begin < 1000); Yield(1);
  }
}
static int event;
static volatile u32 entered;
[[gnu::noinline]] static int maximumStack() {
  volatile u8 bytes[1024*1024-8192];
  for (u32 i=0;i<sizeof(bytes);i+=4096) { bytes[i]=(u8)(i/4096); }
  for (u32 i=0;i<sizeof(bytes);i+=4096) { require(bytes[i]==(u8)(i/4096)); }
  return 7;
}
static int waiting(void* argument) {
  ++entered; require(sino::event::wait(event)==0);
  return argument ? 7 : maximumStack();
}
[[gnu::noinline]] static int touch(void* argument) {
  volatile u8 bytes[192*1024];
  for (u32 i=0;i<sizeof(bytes);i+=4096) { bytes[i]=37; }
  require(bytes[0]==37 && bytes[sizeof(bytes)-4096]==37);
  if (argument) { Log("STACK RESIDENT READY\n"); for(;;) Yield(1); }
  return 7;
}
static int empty(void*) { return 7; }
static void join(int tid) {
  ThreadResult result; require(tid>0 && sino::thread::join(tid,&result,2000)==0 && result.code==7);
}
static int create(sino::thread::Entry fn, void* arg=nullptr) {
  return sino::thread::create(fn,arg,ThreadCreateFlags::Joinable,1024*1024);
}
[[gnu::noinline]] static void descend(u32 depth) {
  volatile u8 frame[4096];
  frame[0]=(u8)depth;
  frame[4095]=(u8)~depth;
  if (depth) descend(depth-1);
  else require((u32)frame >= USER_MAIN_STACK_BASE && USER_MAIN_STACK_TOP-(u32)frame >= 128*4096);
  require(frame[0]==(u8)depth && frame[4095]==(u8)~depth);
}
static int run(const char* mode) {
  if (streq(mode,"/stack-main-child")) {
    const auto* v=StartupVector();
    require(v && v->argc==2 && v->envc==1);
    const u32 argv=v->argv, envp=v->envp;
    descend(128);
    require(StartupVector()==v && v->argv==argv && v->envp==envp &&
            streq(((char**)argv)[0],"main-stack") && streq(((char**)argv)[1],"/stack-main-child") &&
            streq(((char**)envp)[0],"STACK=kept"));
    require(api(SYS_TIME,USER_ARGUMENTS,12,0)==S_INVALID &&
            api(SYS_TIME,USER_MAIN_STACK_BASE-4,12,0)==S_INVALID &&
            api(SYS_TIME,USER_MAIN_STACK_BASE,12,0)==S_OK);
    return 47;
  }
  if (streq(mode,"/stack-main")) {
    ProcessCreateSpec s{};
    s.size=sizeof(s); s.version=1; s.policy=PROCESS_STRICT;
    s.image_directory=StartDirectory(); s.path=(u32)"boot/probe.snx";
    const char* args[]={"main-stack","/stack-main-child"};
    const char* env[]={"STACK=kept",nullptr};
    u32 pid=0;
    int h=CreateProcessVector(&s,&pid,2,args,env);
    ProcessCompletion result{};
    require(h>0 && !WaitProcess(h,&result,1000) && !Close(h) && result.code==47);
    Log("MAIN VECTOR PASS\n"); return 0;
  }
  if (streq(mode,"/stack-deep")) {
    descend(128);
    require(streq(Arguments(),"/stack-deep"));
    Log("MAIN DEEP PASS\n"); return 0;
  }
  if (streq(mode,"/stack-lazy")) {
    const int low=inspect(0x916); require(inspect(0x917)==2 && inspect(0x918)==0);
    event=sino::event::create(); require(event>0);
    int ids[63]; for(u32 i=0;i<63;++i) { ids[i]=create(waiting,(void*)i); require(ids[i]>0); }
    while(entered<63) Yield(0);
    require(inspect(0x918)==63 && inspect(0x917)==128);
    // All pages come from high in this 4 GiB specialty; low-only boot tests the other pool.
    require(low==0 && inspect(0x916)==0);
    Log("STACK LAZY READY\n"); pressure(true); Log("STACK LAZY ACK\n"); pressure(false);
    require(sino::event::set(event,true)==0);
    for(int id:ids) join(id);
    require(inspect(0x918)==0 && inspect(0x917)==2 && inspect(0x916)==low && Close(event)==0);
    Log("STACK LAZY PASS\n"); return 0;
  }
  if (streq(mode,"/stack-admission")) {
    Log("STACK ADMISSION READY\n"); pressure(true);
    require(create(empty)==S_NOMEM && inspect(0x917)==2 && inspect(0x918)==0);
    Log("STACK ADMISSION DENIED\n"); pressure(false); join(create(empty));
    Log("STACK ADMISSION PASS\n"); return 0;
  }
  if (streq(mode,"/stack-oom") || streq(mode,"/stack-oom-hard")) {
    join(create(touch)); require(inspect(0x918)==0); Log("STACK OOM PASS\n"); return 0;
  }
  if (streq(mode,"/stack-reclaim")) {
    require(create(touch,(void*)1)>0); for(;;) Yield(1);
  }
  const u32 p=AnonMap(16*4096); require(AnonMapStatus(p)==0);
  for(u32 i=0;i<16*4096;i+=4096) *(volatile u8*)(p+i)=1;
  Log("STACK ANON READY\n"); for(;;) Yield(1);
}
}
#endif
