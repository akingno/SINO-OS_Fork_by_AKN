#ifndef PAVONIS_MEMORY_PERFORMANCE_PROBE_H
#define PAVONIS_MEMORY_PERFORMANCE_PROBE_H
namespace memoryperf {
static u32 now() { return StreamTicks(); }
static volatile u8* populate(u32 bytes) {
  const u32 base=AnonMap(bytes); require(AnonMapStatus(base)==S_OK,"performance allocation");
  auto* p=reinterpret_cast<volatile u8*>(base);
  for(u32 n=0;n<bytes;n+=4096) p[n]=1;
  return p;
}
static PipePair ping{}, pong{};
static int echo(void*) {
  char byte;
  while (StreamReadBlocking(ping.read,&byte,1,1000)==1) {
    require(StreamWriteBlocking(pong.write,&byte,1,1000)==1,"echo reply");
  }
  return 0;
}
static void exchange() {
  char byte;
  require(StreamWriteBlocking(ping.write,"P",1,1000)==1 &&
    StreamReadBlocking(pong.read,&byte,1,1000)==1 && byte=='P',"ping pong bytes");
}
static int run(const char* mode) {
  constexpr u32 Bytes=16*1024*1024;
  if(streq(mode,"perf-exit-large")) {
    CliInfo cli{}; require(QueryCliInfo(&cli)==S_OK,"large exit streams");
    populate(1024u*1024*1024); char byte;
    require(StreamWrite(cli.out,"R",1)==1 && StreamReadBlocking(cli.in,&byte,1,2000)==1,"large exit barrier");
    return 0;
  }
  if(streq(mode,"perf-pingpong")) {
    PipePair input{},output{};
    require(PipeCreate(16,&input)==S_OK && PipeCreate(16,&output)==S_OK,"exit pipes");
    const char args[]="perf-exit-large"; const u32 offset=0;
    const int h=TestCreate("/boot/reclaim.xqtb",1,sizeof(args),args,&offset,0,0,input.read,output.write,output.write);
    require(h>0,"large exit child"); char byte;
    require(StreamReadBlocking(output.read,&byte,1,3000)==1 && byte=='R',"1 GiB resident before measurement");
    require(PipeCreate(1,&ping)==S_OK && PipeCreate(1,&pong)==S_OK,"ping pong pipes");
    const int tid=pavonis::thread::create(echo); require(tid>0,"echo thread");
    u32 begin=now(),baseline=0;
    do { exchange(); ++baseline; } while(now()-begin<30);
    const u32 baselineTicks=now()-begin;
    require(StreamWrite(input.write,"E",1)==1,"begin large exit");
    begin=now(); u32 concurrent=0; ProcessCompletion result{}; int status;
    do {
      exchange(); ++concurrent;
      status=GetProcessResult(h,&result);
      require(status==S_OK || status==S_AGAIN,"exit completion status");
    } while(status==S_AGAIN);
    const u32 elapsed=now()-begin;
    require(result.reason==PROCESS_EXITED && !result.code && elapsed && baseline>20 &&
      (u64)concurrent*baselineTicks*3 >= (u64)baseline*elapsed,"ping pong retains one third throughput during 1 GiB cleanup");
    Log("PERF PINGPONG PASS\n");
    Close(ping.write); ThreadResult joined{};
    require(pavonis::thread::join(tid,&joined,1000)==S_OK && !joined.code,"echo cleanup");
    Close(ping.read); Close(pong.read); Close(pong.write);
    Close(h); Close(input.read); Close(input.write); Close(output.read); Close(output.write);
    return 0;
  }
  if(streq(mode,"perf-account-child")) {
    CliInfo cli{}; require(QueryCliInfo(&cli)==S_OK,"performance streams");
    auto* p=populate(Bytes); char byte='R';
    require(StreamWrite(cli.out,&byte,1)==1 && StreamReadBlocking(cli.in,&byte,1,500)==1,"accounting start barrier");
    const u32 begin=now();
    while(now()-begin<30) {
      require(pavonis::mprotect((void*)p,Bytes,MemoryProtection::Read)==S_OK,"performance protect");
      require(pavonis::mprotect((void*)p,Bytes,MemoryProtection::ReadWrite)==S_OK,"performance restore");
    }
    byte='F'; require(StreamWrite(cli.out,&byte,1)==1 && StreamReadBlocking(cli.in,&byte,1,500)==1,"accounting finish barrier");
    return 0;
  }
  if(streq(mode,"perf-account")) {
    PipePair input{},output{}; require(PipeCreate(16,&input)==S_OK && PipeCreate(16,&output)==S_OK,"performance pipes");
    const char args[]="perf-account-child"; const u32 offset=0;
    const int h=TestCreate("/boot/reclaim.xqtb",1,sizeof(args),args,&offset,0,0,input.read,output.write,output.write);
    require(h>0,"performance child"); u32 pid=0;
    for(const auto& c:test_children) if(c.handle==h) pid=c.pid;
    char byte; require(StreamReadBlocking(output.read,&byte,1,1000)==1 && byte=='R',"prepared range");
    ProcessInfoV2 before{sizeof(before),2},after{sizeof(after),2};
    require(ProcessDetails(pid,&before)==S_OK,"before CPU");
    require(StreamWrite(input.write,"G",1)==1 && StreamReadBlocking(output.read,&byte,1,1000)==1 && byte=='F',"range work finished");
    require(ProcessDetails(pid,&after)==S_OK && after.cpu_us-before.cpu_us>50000 && after.scheduling_level>0,"range work charged and demoted");
    require(StreamWrite(input.write,"E",1)==1,"release child"); ProcessCompletion result{};
    require(WaitProcess(h,&result,1000)==S_OK && !result.code,"performance child result");
    Close(h); Close(input.read); Close(input.write); Close(output.read); Close(output.write);
  } else if(streq(mode,"perf-exit")) {
    populate(64*1024*1024); Log("PERF EXIT READY\n"); return 0;
  } else {
    auto* p=populate(Bytes); const u32 begin=now();
    require(AnonUnmap((void*)p)==S_OK && now()-begin<=10,"16 MiB unmap under CPU load within 100 ms");
  }
  Log("MEMORY PERF PASS\n"); return 0;
}
}
#endif
