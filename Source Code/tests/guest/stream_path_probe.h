// fstest modes for end-to-end streams and an opt-in capacity comparison.
namespace path_probe {
static u8 pattern(u32 at) { return (u8)((at*37u) ^ (at>>8) ^ (at>>17)); }
static int forward() {
  for (;;) {
    int n=StreamReadBlocking(cli.in,data,sizeof(data),500);
    if (!n) return 0;
    if (n<0) return 1;
    int rc=StreamWriteAll(cli.out,data,(u32)n);
    if (rc) return rc==S_CLOSED ? 2 : 3;
  }
}
static int fail_sink() {
  return StreamReadBlocking(cli.in,data,1,500)==1 && !Close(cli.in) ? 7 : 8;
}
static int start(const char* mode,u32 in,u32 out) {
  int h=stream_test::stream_child(mode,in,out);
  check(h>0,"launch directory-free forwarder");
  return h;
}
static void transfer(int source,bool fail) {
  int target=stream_test::fresh();
  int in=stream_test::derive(source,STREAM_MODE_READ);
  int out=stream_test::derive(target,STREAM_MODE_WRITE);
  PipePair a{},b{};
  check(!PipeCreate(PIPE_DEFAULT_BYTES,&a) && !PipeCreate(PIPE_DEFAULT_BYTES,&b),"chain pipes");
  int children[]={start("c-stream-forward",in,a.write),start("c-stream-forward",a.read,b.write),
                  start(fail?"c-stream-fail":"c-stream-forward",b.read,out)};
  check(!Close(in) && !Close(out) && !Close(a.read) && !Close(a.write) &&
        !Close(b.read) && !Close(b.write),"drop all parent endpoints");
  for (int i=2;i>=0;--i) {
    ProcessCompletion r{};
    check(!WaitProcess(children[i],&r,1000) && r.reason==PROCESS_EXITED &&
          r.code==(fail?(i==2?7:2):0) && !Close(children[i]),"forwarder EOF or upstream broken pipe");
  }
  auto stat=stat_file(target);
  check(stat.length==(fail?0:stat_file(source).length),"chain length");
  for (u32 at=0;at<stat.length;) {
    int n=FileReadAtV2(target,at,data,sizeof(data));
    check(n>0,"read chain output");
    for (int i=0;i<n;++i) check(data[i]==pattern(at+i),"chain byte order");
    at+=n;
  }
  check(!FileReadAtV2(target,stat.length,data,1) && !Close(target),"chain EOF");
}
static int chain() {
  int source=OpenAtV2(root,"home/user/stream-source",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_TRUNCATE);
  check(source>0,"chain source");
  constexpr u32 total=4*65536+173;
  for (u32 at=0;at<total;) {
    u32 n=total-at>sizeof(data)?sizeof(data):total-at;
    for (u32 i=0;i<n;++i) data[i]=pattern(at+i);
    int done=FileWriteAtV2(source,at,data,n);
    check(done>0,"populate binary source");
    at+=done;
  }
  transfer(source,true);
  // A successful rebuild also checks the full binary transfer and EOF.
  transfer(source,false);
  return Close(source);
}
static int asymmetric(bool reverse) {
  u32 marker=reverse?cli.out:cli.err, bulk=reverse?cli.err:cli.out;
  int n=StreamReadBlocking(cli.in,data,sizeof(data),200);
  if (n!=4096 || StreamRead(cli.in,data+4096,1)!=0) return 1;
  for (int i=0;i<n;++i) if (data[i]!=pattern(i)) return 2;
  for (u32 block=0;block<4;++block) {
    for (u32 i=0;i<sizeof(data);++i) data[i]=pattern(block*sizeof(data)+i);
    if (StreamWriteAll(bulk,data,sizeof(data))) return 3;
    if (block==1 && StreamWriteAll(marker,"M",1)) return 4;
  }
  return 0;
}

constexpr u32 totalBytes=1024*1024+173;
static PipePair links[7];
static u8 buffers[8][65536];
static u32 stages,chunk;
static int gate;
static bool slow;
static int worker(void* opaque) {
  u32 index=(u32)opaque;
  u8* buf=buffers[index];
  if (pavonis::event::wait(gate,500)) return 1;
  u32 at=0;
  for (;;) {
    u32 count=0;
    if (!index) {
      if (at==totalBytes) break;
      count=totalBytes-at<chunk?totalBytes-at:chunk;
      for (u32 i=0;i<count;++i) buf[i]=pattern(at+i);
    } else {
      int n=StreamReadBlocking(links[index-1].read,buf,chunk,500);
      if (n<0) return 2;
      if (!n) break;
      count=n;
    }
    if (index+1<stages) {
      if (StreamWriteAll(links[index].write,buf,count)) return 3;
    } else {
      for (u32 i=0;i<count;++i) if (buf[i]!=pattern(at+i)) return 4;
      // Delay by bytes consumed, independent of short reads and request size.
      if (slow && (at>>16)!=((at+count)>>16)) Yield(1);
    }
    at+=count;
  }
  if (index && Close(links[index-1].read)) return 5;
  if (index+1<stages && Close(links[index].write)) return 6;
  return at==totalBytes ? 0 : 7;
}
static u64 cycles() {
  u32 low,high;
  __asm__ volatile("xorl %%eax,%%eax; cpuid; rdtsc":"=a"(low),"=d"(high)::"ebx","ecx","memory");
  return ((u64)high<<32)|low;
}
static int measure(int argc,char** args) {
  if (argc!=4) return 1;
  stages=streq(args[1],"chain")?8:2;
  slow=streq(args[1],"slow");
  u32 capacity=streq(args[2],"4")?4096:streq(args[2],"16")?16384:65536;
  chunk=streq(args[3],"4")?4096:65536;
  gate=pavonis::event::create();
  check(gate>0,"start gate");
  for (u32 i=1;i<stages;++i) check(!PipeCreate(capacity,&links[i-1]),"allocate benchmark ring");
  int threads[8]{};
  for (u32 i=0;i<stages;++i) {
    memset(buffers[i],0,sizeof(buffers[i]));
    threads[i]=pavonis::thread::create(worker,(void*)i);
    check(threads[i]>0,"capacity worker");
  }
  Yield(2);
  u64 start=cycles();
  check(!pavonis::event::set(gate,true),"release workers");
  for (u32 i=0;i<stages;++i) stream_test::join_worker(threads[i]);
  u64 elapsed=cycles()-start;
  u32 result[]={(u32)elapsed,(u32)(elapsed>>32),totalBytes,stages,capacity,chunk};
  send(result,sizeof(result));
  return Close(gate);
}
}
