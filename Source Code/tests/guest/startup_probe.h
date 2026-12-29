#pragma once
// Included inside processprobe to share session, wait and cleanup helpers.
static void checkStartupLayout() {
  ProcessCreateSpec v{};
  v.size=sizeof(v); v.version=1; v.policy=PROCESS_STRICT;
  v.image_directory=StartDirectory(); v.path=(u32)"boot/probe.xqtb";
  v.startup_flags=STARTUP_VECTOR;
  u32 pid=0, zero=0;
  static char block[STARTUP_MAX];
  copy(block,"/oom-startup");
  v.argc=v.envc=1; v.offsets=v.env_offsets=(u32)&zero;
  v.argv=(u32)block; v.argv_bytes=strlen(block)+1;
  v.env_bytes=STARTUP_MAX-16-v.argv_bytes;
  block[v.argv_bytes]='X'; block[v.argv_bytes+1]='=';
  for (u32 i=v.argv_bytes+2;i<STARTUP_MAX-17;i++) block[i]='a';
  require(CreateProcess(&v,&pid)==S_NOMEM && !pid,"partial startup rollback");
  v.path=(u32)"boot/hello-fixture.xqtb";
  ++v.env_bytes;
  require(CreateProcess(&v,&pid)==S_LIMIT && !pid,"combined overflow");
  --v.env_bytes; v.env_offsets=1;
  require(CreateProcess(&v,&pid)<0 && !pid,"bad vector pointer");
  v.env_offsets=(u32)&zero; block[v.argv_bytes]='=';
  require(CreateProcess(&v,&pid)==S_INVALID && !pid,"empty name");
  block[v.argv_bytes]='X'; zero=1;
  require(CreateProcess(&v,&pid)==S_INVALID && !pid,"offset hole");
  zero=0;
  int held=CreateProcess(&v,&pid);
  ProcessCompletion finished{};
  require(held>0 && !WaitProcess(held,&finished,2000) && finished.code==45,"exact startup budget");
  absent(pid);
  v.argc=v.envc=v.argv_bytes=v.env_bytes=v.argv=v.offsets=v.env_offsets=0;
  require(done(CreateProcess(&v,&pid)).code==42 && !Close(held),"empty vectors with previous WAIT open");
}

static void checkEnvironment() {
  ProcessCreateSpec v{};
  v.size=sizeof(v); v.version=1; v.policy=PROCESS_STRICT;
  v.image_directory=StartDirectory(); v.path=(u32)"boot/hello-fixture.xqtb";
  u32 pid=0;
  static const char* many[1100];
  static char value[5001];
  for (auto& arg:many) arg="";
  many[0]="wide";
  memset(value,'z',5000);
  require(!setenv("LONG",value,1) && !setenv("A","parent",1),"environment setup");
  v.directory=v.image_directory;
  v.directory_rights=FS_LOOKUP|FS_EXECUTE;
  require(done(CreateProcessVector(&v,&pid,1100,many)).code==46 &&
          streq(getenv("A"),"parent"),"large vector and grandchild isolation");
  v.directory=v.directory_rights=0;
  const char* custom[]={"A=first","A==x",nullptr};
  const char* single[]={"replacement"};
  require(done(CreateProcessVector(&v,&pid,1,single,custom)).code==48,"replacement last wins");
  require(done(CreateProcessVector(&v,&pid,0,nullptr,custom+2)).code==42,"explicit empty");
  require(!unsetenv("LONG") && !unsetenv("A"),"clear exported environment");
  int tid=pavonis::thread::create([](void*) {
    for (int i=0;i<32;++i) {
      if (setenv("R",i%2?"one":"two",1)) return 1;
      Yield(0);
    }
    return 0;
  });
  for (int i=0;i<32;++i) {
    char** env=nullptr;
    require(!ExportEnvironment(&env),"export environment");
    Yield(0);
    require(!env[0] || (!env[1] && (streq(env[0],"R=one") || streq(env[0],"R=two"))),"stable snapshot");
    free(env);
  }
  ThreadResult joined{};
  require(tid>0 && !pavonis::thread::join(tid,&joined,1000) && !joined.code && !unsetenv("R"),"concurrent update");
}

static void checkLegacyArguments() {
  static char arguments[3073]; copy(arguments, "/p16-args"); u32 offsets[2] = {0, strlen(arguments) + 1};
  for (u32 i = offsets[1]; i < 3071; ++i) { arguments[i] = 'X'; }
  int target = TestCreate("/boot/probe.xqtb", 2, 3072, arguments, offsets);
  require(target > 0 && !done(target).code, "3072 byte direct create");
  require(TestCreate("/boot/probe.xqtb", 2, 3073, arguments, offsets) == S_INVALID, "3073 bytes rejected");
  int control = TerminalCreate(80, 25); int root = session(control, "/p16-submit");
  require(TestCreate("/boot/probe.xqtb",0,0,nullptr,nullptr,0,0,0,0,0,false,control,1)==S_INVALID,
          "retired request id rejected");
  require(!done(root).code, "long command delivered once"); Close(control);
}
