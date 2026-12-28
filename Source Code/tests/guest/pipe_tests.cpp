#include "process_create.h"
/* Pipe and standard stream contracts over fixed wire numbers. */
#include "sdk.h"
#include "handle_fixture.h"
#include "stream.h"
#define PIPE_CREATE_CALL 0x147u
#define STREAM_READY_CALL 0x148u
#define PIPE_LIMITS_CALL 0x149u
#define PEER_CLOSED (-12)
#define WAIT_TIMEOUT (-13)
typedef struct { u32 read, write; } Pair;
static u32 checks;
static u8 data[512], output[512];
static CliInfo cli;
static Pair quota[8];
static int held[24];
static void require(int ok, const char* why) {
  checks++;
  if (!ok) { Log("PIPE SELFTEST FAIL: "); Log(why); Log("\n"); Exit(1); }
}
static int make(u32 capacity, Pair* out) { return api(PIPE_CREATE_CALL, capacity, (u32)out, sizeof(*out)); }
static int ready(u32 h) { return api(STREAM_READY_CALL, h, 0, 0); }
static int transfer(int read, u32 h, const void* p, u32 bytes) {
  return api(read ? SYS_STREAM_READ : SYS_STREAM_WRITE, h, (u32)p, bytes);
}
static int waiting(int read, u32 h, void* p, u32 bytes) {
  return read ? StreamReadFor((int)h, p, bytes, 1000) : StreamWriteFor((int)h, p, bytes, 1000);
}
static struct { int child, reader; } reports[4];
static int start(const char* mode, u32 in, u32 out, u32 err, const char* path = "/boot/pipetest.xqtb") {
  PipePair report{};
  bool counted = !out && (streq(mode, "consume") || streq(mode, "drain"));
  if (counted) { int result = PipeCreate(64, &report); if (result) { return result; } out = report.write; }
  const u32 offset = 0;
  int child = TestCreate(path, 1, strlen(mode) + 1, mode, &offset, 0, 0, in, out, err);
  if (counted) {
    Close(report.write);
    if (child < 0) { Close(report.read); }
    else { for (auto& entry : reports) { if (!entry.child) { entry = {child, (int)report.read}; break; } } }
  }
  return child;
}
static ProcessCompletion wait_result(int h, u32 reason) {
  require(h > 0, "explicit standard-stream launch");
  ProcessCompletion result;
  require(ProcessWaitFor(h, &result, 2000) == 0 && result.reason == reason && !result.code,
          "owned completion reaches expected terminal reason");
  return result;
}
static u32 reported_count(int child) {
  u32 count = 0;
  for (auto& entry : reports) {
    if (entry.child == child) {
      require(StreamRead(entry.reader, &count, sizeof(count)) == sizeof(count), "explicit report pipe");
      Close(entry.reader); entry = {}; return count;
    }
  }
  require(false, "missing report pipe"); return 0;
}
static int blocking_transfer(int reading, u32 handle, void* buffer, u32 bytes, u32 timeout) {
  u32 call = reading ? SYS_STREAM_READ : SYS_STREAM_WRITE;
  __asm__ volatile("int $0x80" : "+a"(call)
                   : "b"(handle), "c"(buffer), "d"(STREAM_BLOCK_FLAG | bytes), "S"(timeout)
                   : "memory", "cc");
  return (int)call;
}
typedef struct {
  int reading;
  u32 handle, timeout, bytes;
  u8* buffer;
  volatile int started, done, result;
  volatile u32 elapsed;
  volatile u32 finished;
} WaitProbe;
static WaitProbe probes[2];
static int pipe_wait_worker(void* argument) {
  auto* probe = static_cast<WaitProbe*>(argument);
  u32 start = StreamTicks();
  probe->started = 1;
  probe->result = blocking_transfer(probe->reading, probe->handle, probe->buffer, probe->bytes, probe->timeout);
  probe->finished = StreamTicks();
  probe->elapsed = probe->finished - start;
  probe->done = 1;
  return S_OK;
}
static void begin_wait(int i, int reading, u32 handle, u8* buffer, u32 timeout, u32 bytes=1) {
  probes[i] = (WaitProbe){.reading=reading, .handle=handle, .timeout=timeout, .bytes=bytes, .buffer=buffer};
  require(sino::thread::create(pipe_wait_worker, &probes[i], ThreadCreateFlags::Detached) > 0,
          "start pipe waiter");
  u32 start = StreamTicks();
  while (!probes[i].started && StreamTicks() - start < 30) Yield(1);
  Yield(4);
  require(probes[i].started && !probes[i].done, "pipe call stays pending");
}
static int finish_wait(int i) {
  u32 start = StreamTicks();
  while (!probes[i].done && StreamTicks() - start < 100) Yield(1);
  require(probes[i].done, "pipe waiter finishes");
  return probes[i].result;
}
static int blocking_case(const char* mode) {
  Pair pair;
  require(make(1, &pair) == 0, "create blocking pipe");
  if (streq(mode, "read-wake")) {
    begin_wait(0, 1, pair.read, output, 0);
    require(transfer(0, pair.write, (void*)"R", 1) == 1 &&
            finish_wait(0) == 1 && output[0] == 'R', "write wakes reader with its byte");
  } else if (streq(mode, "write-wake") || streq(mode, "write-closed")) {
    require(transfer(0, pair.write, (void*)"A", 1) == 1, "fill pipe");
    data[0] = 'B';
    begin_wait(0, 0, pair.write, data, 0);
    if (streq(mode, "write-wake")) {
      require(transfer(1, pair.read, output, 1) == 1 && output[0] == 'A' &&
              finish_wait(0) == 1 && transfer(1, pair.read, output, 1) == 1 &&
              output[0] == 'B', "read wakes writer and preserves byte order");
    } else {
      int duplicate = api(SYS_DUP, pair.read, 1, 0);
      require(duplicate > 0 && Close((int)pair.read) == 0, "close one of two readers");
      pair.read = 0;
      Yield(4);
      require(!probes[0].done && ready(pair.write) == 0, "remaining reader keeps full pipe connected");
      require(Close(duplicate) == 0 && finish_wait(0) == S_CLOSED &&
              ready(pair.write) == STREAM_HANGUP, "last reader close wakes writer with hangup");
    }
  } else if (streq(mode, "read-eof")) {
    int duplicate = api(SYS_DUP, pair.write, 2, 0);
    require(duplicate > 0, "duplicate writer");
    begin_wait(0, 1, pair.read, output, 0);
    require(Close((int)pair.write) == 0, "close one writer");
    pair.write = 0;
    Yield(4);
    require(!probes[0].done && Close(duplicate) == 0 && finish_wait(0) == 0, "last writer close wakes reader with EOF");
  } else if (streq(mode, "read-timeout")) {
    output[0] = 0x5a;
    u32 start = StreamTicks();
    require(blocking_transfer(1, pair.read, output, 1, 5) == S_TIMEOUT &&
            StreamTicks() - start >= 5 && output[0] == 0x5a, "timeout preserves read output");
  } else if (streq(mode, "contended-read")) {
    begin_wait(0, 1, pair.read, output, 40);
    begin_wait(1, 1, pair.read, output + 1, 40);
    require(transfer(0, pair.write, (void*)"R", 1) == 1, "wake both contenders");
    int a = finish_wait(0), b = finish_wait(1);
    require((a == 1 && output[0] == 'R' && b == S_TIMEOUT && probes[1].elapsed >= 40) ||
            (b == 1 && output[1] == 'R' && a == S_TIMEOUT && probes[0].elapsed >= 40),
            "only one reader consumes the byte; the other waits again");
  } else if (streq(mode, "local-close")) {
    begin_wait(0, 1, pair.read, output, 0);
    int duplicate = api(SYS_DUP, pair.read, 1, 0);
    require(duplicate > 0 && Close((int)pair.read) == 0, "close exact waited handle with duplicate alive");
    int replacement = handle_fixture::duplicateIntoClosedSlot(duplicate, 1, pair.read);
    require(replacement > 0 && (u32)replacement != pair.read &&
            finish_wait(0) == S_BADHANDLE && Close(replacement) == 0, "slot reuse cannot redirect wait");
    pair.read = (u32)duplicate;
    begin_wait(0, 1, pair.read, output, 0);
    require(Close((int)pair.read) == 0 && (StreamReady((int)pair.write) & STREAM_HANGUP),
            "last reader close exposes hangup before sleeper unwinds");
    require(finish_wait(0) == S_BADHANDLE, "closed reader unwinds");
    pair.read = 0;
  } else if (streq(mode, "unmap")) {
    const u32 address = AnonMap(4096);
    require(address >= USER_DYNAMIC_BASE && address < USER_DYNAMIC_END, "map waiter buffer");
    begin_wait(0, 1, pair.read, (u8*)address, 0);
    require(AnonUnmap((void*)address) == 0 && transfer(0, pair.write, (void*)"U", 1) == 1 &&
            finish_wait(0) == S_INVALID && transfer(1, pair.read, output, 1) == 1 &&
            output[0] == 'U', "retry revalidates the buffer before consuming pipe data");
  } else if (streq(mode, "wire")) {
    const u32 address = AnonMap(RUN_IO_MAX);
    require(address >= USER_DYNAMIC_BASE && address < USER_DYNAMIC_END, "map maximum transfer buffer");
    require(blocking_transfer(1, pair.read, (void*)0, 0, 0) == 0 &&
            blocking_transfer(1, pair.read, output, RUN_IO_MAX + 1, 1) == S_INVALID &&
            blocking_transfer(1, pair.read, output, 1, STREAM_WAIT_MAX + 1) == S_INVALID &&
            blocking_transfer(1, pair.write, output, 1, 1) == S_BADHANDLE &&
            blocking_transfer(0, cli.in, output, 1, 1) == S_BADHANDLE &&
            blocking_transfer(1, cli.in, output, 1, 1) == 0 &&
            StreamRead((int)cli.in, output, 1) == 0, "blocking wire argument validation");
    require(transfer(0, pair.write, (void*)"M", 1) == 1 &&
            blocking_transfer(1, pair.read, (void*)address, RUN_IO_MAX, STREAM_WAIT_MAX) == 1 &&
            *(u8*)address == 'M' && AnonUnmap((void*)address) == 0, "maximum size and timeout retain short transfers");
  } else {
    require(0, "unknown blocking pipe case");
  }
  require((!pair.read || Close((int)pair.read) == 0) &&
          (!pair.write || Close((int)pair.write) == 0), "release pipe case endpoints");
  return 0;
}
static int child(void) {
  require(QueryCliInfo(&cli) == 0 && cli.argc == 1, "child launch context");
  const char* mode = cli.bytes + cli.offsets[0];
  StartInfo info;
  require(QueryStartInfo(&info) == 0 && info.policy == PROCESS_STRICT && !info.caps,
          "pipe binding does not downgrade policy");
  if (mode[0] == 'b' && mode[1] == ':') return blocking_case(mode + 2);
  if (streq(mode,"pipe-oom")) {
    Pair p{77,88};
    require(make(4097,&p)==S_NOMEM && p.read==77 && p.write==88, "second page failure preserves output");
    require(make(4097,&p)==0 && Close(p.read)==0 && Close(p.write)==0, "retry after page rollback");
    return 0;
  }
  if (streq(mode,"atomic-a") || streq(mode,"atomic-b")) {
    const u32 length = mode[7]=='a' ? 113 : 79;
    memset(data,mode[7],length);
    for (u32 i=0;i<64;++i)
      require(waiting(0,cli.out,data,length)==(int)length,"atomic writer must not return a prefix");
    return 0;
  }
  if (streq(mode,"quota")) {
    for (auto& p : quota) require(make(1,&p)==0,"reserve eight pipes");
    require(StreamWrite(cli.out,"R",1)==1,"quota ready");
    return StreamReadBlocking(cli.in,data,1,2000)==0 ? 0 : 1;
  }
  if (streq(mode, "close-reader")) { require(Close((int)cli.in) == 0, "early reader close"); return 0; }
  if (streq(mode, "shared-writer")) {
    require(StreamWrite((int)cli.out, "X", 1) == 1 && Close((int)cli.out) == 0,
            "close stdout while stderr shares writer");
    Yield(2);
    require(StreamWrite((int)cli.err, "Y", 1) == 1 && Close((int)cli.err) == 0,
            "stderr retains writer until its own close");
    Yield(2); return 0;
  }
  if (streq(mode, "blocked-writer")) {
    waiting(0, cli.out, (void*)"x", 1);
    require(0, "blocked writer must be canceled or timed out");
  }
  if (streq(mode, "foreign") || (mode[0] == 'f' && mode[1] == ':')) {
    if (mode[1] == ':') {
      u32 handle = 0;
      for (u32 i = 2; mode[i]; i++) handle = handle * 10 + (u32)(mode[i] - '0');
      require(ready(handle) == S_BADHANDLE && transfer(1, handle, output, 1) == S_BADHANDLE,
              "parent handle number is not a child grant");
    }
    require(!cli.in && transfer(1, cli.in, output, 0) == S_BADHANDLE && ready(cli.in) == S_BADHANDLE, "unbound input is not an implicit finite stream");
    Pair local;
    require(make(2, &local) == 0 && Close((int)local.read) == 0 && Close((int)local.write) == 0,
            "strict process can create local pipe objects");
    return 0;
  }
  int producer = streq(mode, "produce") || streq(mode, "expect-closed") || streq(mode, "fault-writer");
  u32 total = streq(mode, "fault-writer") ? 31u : 12289u, count = 0;
  if (producer) {
    while (count < total) {
      u32 chunk = total - count; if (chunk > 113) chunk = 113;
      for (u32 i = 0; i < chunk; i++) data[i] = (u8)((count + i) * 37 + 11);
      int n = waiting(0, cli.out, data, chunk);
      if (n == PEER_CLOSED && streq(mode, "expect-closed")) return 0;
      require(n > 0 && (u32)n <= chunk, "producer makes bounded progress"); count += (u32)n;
    }
    if (streq(mode, "fault-writer")) __asm__ volatile("ud2");
    require(!streq(mode, "expect-closed"), "producer must observe closed reader");
  } else {
    for (;;) {
      int n = waiting(1, cli.in, output, 43);
      require(n >= 0, "consumer does not stall or fail");
      if (!n) break;
      for (int i = 0; i < n; i++) require(output[i] == (u8)((count + (u32)i) * 37 + 11), "binary pipe byte ordering");
      count += (u32)n;
    }
    require(streq(mode, "drain") ? count == 31 : count == total, "EOF only after every producer byte");
    require(StreamWrite((int)cli.out, &count, 4) == 4, "consumer report travels through explicit pipe");
  }
  return 0;
}
static bool same_bytes(const u8* a, const void* other, u32 bytes) {
  const auto* b=static_cast<const u8*>(other);
  for (u32 i=0;i<bytes;++i) if (a[i]!=b[i]) return false;
  return true;
}
static void release_pair(Pair pair) {
  require(Close(pair.read)==0 && Close(pair.write)==0,"release test pipe");
}
static void page_cases() {
  int child = start("pipe-oom",0,0,0);
  wait_result(child,PROCESS_EXITED);
  require(Close(child)==0,"release fault probe");
  const u32 address=AnonMap(2*PIPE_MAX_BYTES);
  require(AnonMapStatus(address)==S_OK,"large transfer buffers");
  auto* src=(u8*)address;
  auto* dst=src+PIPE_MAX_BYTES;
  for (u32 i=0;i<PIPE_MAX_BYTES;++i) src[i]=(u8)(i*37+(i>>8));
  const u32 sizes[]={1,4095,4096,4097,8191,65536};
  for (u32 capacity : sizes) {
    Pair p{};
    require(make(capacity,&p)==0,"multi-page capacity");
    const int shift=capacity>4095 ? 4095 : 1;
    require(transfer(0,p.write,src,shift)==shift && transfer(1,p.read,dst,shift)==shift,"move ring head");
    const int block=capacity>=4096 ? 4096 : (int)capacity;
    require(transfer(0,p.write,src,block)==block && transfer(1,p.read,dst,block)==block &&
            same_bytes(src,dst,block),"atomic cross-page and wrap");
    require(transfer(0,p.write,src,capacity)==(int)capacity && ready(p.write)==0 &&
            transfer(1,p.read,dst,capacity)==(int)capacity && same_bytes(src,dst,capacity),
            "full ring preserves all bytes");
    release_pair(p);
  }
  Pair p{};
  require(make(4097,&p)==0 && transfer(0,p.write,src,2)==2 &&
          transfer(0,p.write,src,4096)==S_AGAIN && transfer(0,p.write,src,4097)==4095,
          "4096 is atomic, 4097 may return a prefix");
  release_pair(p);
  // Warm pages above. Measure the whole syscall and the reader's dispatch
  // separately at PIT resolution. Use a generous liveness bound, not a speed target.
  require(make(65536,&p)==0,"large wake fixture");
  begin_wait(0,1,p.read,dst,100);
  const u32 begin=StreamTicks();
  require(transfer(0,p.write,src,65536)==65536 && StreamTicks()-begin<50,
          "64 KiB write returns without a long stall");
  require(finish_wait(0)==1 && probes[0].finished-begin<50 && dst[0]==src[0],
          "reader runs after large copy");
  release_pair(p);
  require(AnonUnmap(src)==S_OK,"release transfer buffers");
}
static void atomic_cases() {
  Pair p{};
  require(make(4,&p)==0 && StreamWrite(p.write,"abc",3)==3 &&
          ready(p.write)==STREAM_WRITABLE && StreamWrite(p.write,"de",2)==S_AGAIN &&
          StreamWrite(p.write,"12345",5)==1 && StreamRead(p.read,output,4)==4 &&
          same_bytes(output,"abc1",4),"capacity bounds atomic size");
  memcpy(data,"XYz",3);
  require(StreamWrite(p.write,"abc",3)==3,"leave one byte free");
  begin_wait(0,0,p.write,data,100,2);
  begin_wait(1,0,p.write,data+2,100,1);
  require(!probes[0].done && !probes[1].done && !ready(p.write) &&
          StreamWrite(p.write,"!",1)==S_AGAIN,"fresh writer cannot bypass queue");
  require(StreamRead(p.read,output,1)==1 && output[0]=='a' && finish_wait(0)==2 &&
          StreamRead(p.read,output,4)==4 && same_bytes(output,"bcXY",4) &&
          finish_wait(1)==1 && StreamRead(p.read,output,1)==1 && output[0]=='z',"FIFO whole write");
  for (int cancel=0;cancel<2;++cancel) {
    require(StreamWrite(p.write,"abc",3)==3,"reserve timeout fixture");
    int head=api(SYS_DUP,p.write,2,0);
    require(head>0,"duplicate head writer");
    begin_wait(0,0,head,data,cancel ? 0 : 40,2);
    begin_wait(1,0,p.write,data+2,150,1);
    if (cancel) require(Close(head)==0,"cancel first writer");
    require(finish_wait(0)==(cancel ? S_BADHANDLE : S_TIMEOUT) && finish_wait(1)==1 &&
            StreamRead(p.read,output,4)==4 && same_bytes(output,"abcz",4),"head removal hands off without partial write");
    if (!cancel) require(Close(head)==0,"close timed out handle");
  }
  require(StreamWrite(p.write,"abc",3)==3,"prepare atomic disconnect");
  begin_wait(0,0,p.write,data,100,2);
  require(Close(p.read)==0 && finish_wait(0)==S_CLOSED && Close(p.write)==0,"disconnect during atomic wait");

  require(make(127,&p)==0,"contended atomic pipe");
  int a=start("atomic-a",0,p.write,0), b=start("atomic-b",0,p.write,0);
  require(a>0 && b>0 && Close(p.write)==0,"two writers share endpoint");
  u32 left=0, na=0, nb=0;
  u8 tag=0;
  for (;;) {
    int n=waiting(1,p.read,output,47);
    require(n>=0,"atomic reader progress");
    if (!n) break;
    for (int i=0;i<n;++i) {
      if (!left) {
        tag=output[i];
        if (tag=='a') { left=113; ++na; }
        else { require(tag=='b',"writer tag"); left=79; ++nb; }
      }
      if (tag!=output[i]) require(false,"interleaved atomic records");
      --left;
    }
  }
  require(!left && na==64 && nb==64 && Close(p.read)==0,"all atomic records delivered");
  wait_result(a,PROCESS_EXITED); wait_result(b,PROCESS_EXITED);
  require(Close(a)==0 && Close(b)==0,"release writer completions");
}
int main(void) {
  if (!streq(Arguments(), "suite")) return child();
  u32 limits[9]; for (u32 i = 0; i < 9; i++) limits[i] = 0xccccccccu;
  require(api(PIPE_LIMITS_CALL, (u32)limits, 36, 0) == 0 && limits[0] == 32 &&
          limits[1] == 1 && limits[2] == 64 && limits[3] == 65536 && limits[4] == 65536 &&
          limits[5] == 60000 && limits[6] == 15 && !limits[7] && limits[8] == 0xccccccccu, "pipe limits wire contract");
  SystemInfo system;
  require(QuerySystemInfo(&system) == 0 && (system.features & 64), "pipe feature advertised");
  StartInfo startup;
  require((system.features & FEATURE_THREAD_WAIT) && QueryStartInfo(&startup) == 0 &&
          (startup.features & FEATURE_THREAD_WAIT), "blocking wait discovery from both queries");
  Pair pair = {0xccccccccu, 0xccccccccu};
  require(make(0, &pair) == S_INVALID && make(65537, &pair) == S_INVALID && pair.read == 0xccccccccu,
          "capacity errors preserve output");
  page_cases();
  atomic_cases();
  require(api(PIPE_CREATE_CALL, 1, USER_BASE, 8) == S_INVALID &&
          api(PIPE_CREATE_CALL, 1, (u32)&pair, 7) == S_INVALID &&
          api(PIPE_LIMITS_CALL, (u32)limits, 31, 0) == S_INVALID &&
          api(PIPE_LIMITS_CALL, (u32)limits, 32, 1) == S_INVALID, "request and output memory validation");
  require(make(3, &pair) == 0 && pair.read > 2 && pair.write > 2 && pair.read != pair.write, "opaque endpoints");
  require(ready(pair.read) == 0 && ready(pair.write) == 2 &&
          api(STREAM_READY_CALL, pair.read, 1, 0) == S_INVALID, "readiness and reserved flags");
  require(transfer(1, pair.read, output, 1) == S_AGAIN && transfer(0, pair.write, (void*)"abcde", 5) == 3 &&
          transfer(0, pair.write, (void*)"x", 1) == S_AGAIN && ready(pair.write) == 0, "short write and full backpressure");
  require(transfer(1, pair.read, (void*)USER_BASE, 1) == S_INVALID &&
          transfer(1, pair.read, output, 2) == 2 && output[0] == 'a' && output[1] == 'b' &&
          transfer(0, pair.write, (void*)"de", 2) == 2 &&
          transfer(1, pair.read, output, 3) == 3 && output[0] == 'c' && output[1] == 'd' && output[2] == 'e',
          "invalid read does not consume and circular buffer wraps");
  require(transfer(0, pair.read, data, 1) == S_BADHANDLE && transfer(1, pair.write, output, 1) == S_BADHANDLE &&
          transfer(0, pair.write, (void*)0x100000, 1) == S_INVALID &&
          transfer(0, pair.write, data, 65537) == S_INVALID, "directions and input bounds");
  int duplicate = api(SYS_DUP, pair.write, 2, 0);
  require(api(SYS_DUP, pair.read, 2, 0) == S_BADHANDLE &&
          api(SYS_DUP, pair.write, 1, 0) == S_BADHANDLE, "duplication cannot change endpoint direction");
  require(duplicate > 0 && Close((int)pair.write) == 0 && transfer(1, pair.read, output, 1) == S_AGAIN &&
          transfer(0, (u32)duplicate, (void*)"\0Z", 2) == 2 && Close(duplicate) == 0,
          "all writer references control EOF");
  require(ready(pair.read) == (1 | 8) && transfer(1, pair.read, output, 4) == 2 && !output[0] && output[1] == 'Z' &&
          ready(pair.read) == (1 | 4 | 8) && transfer(1, pair.read, output, 1) == 0 &&
          transfer(1, pair.read, 0, 0) == 0 && Close((int)pair.read) == 0 && ready(pair.read) == S_BADHANDLE,
          "buffer drains before repeatable EOF and stale handles fail");
  require(make(1, &pair) == 0 && Close((int)pair.read) == 0 && ready(pair.write) == 8 &&
          transfer(0, pair.write, data, 1) == PEER_CLOSED && transfer(0, pair.write, 0, 0) == 0 &&
          Close((int)pair.write) == 0, "last reader close is explicit peer error");
  // Exercise the global cap across address spaces without hitting 24 local handles.
  Pair gate{}, signal{};
  require(!make(1,&gate) && !make(8,&signal),"quota synchronization");
  int holders[7];
  for (auto& h : holders) {
    h=start("quota",gate.read,signal.write,0);
    require(h>0 && StreamReadBlocking(signal.read,data,1,500)==1,"quota holder ready");
  }
  Close(gate.read); Close(signal.write);
  for (u32 i=0;i<6;++i) require(!make(1,&quota[i]),"remaining quota");
  pair.read = pair.write = 0xccccccccu;
  require(make(1,&pair)==S_LIMIT && pair.read==0xccccccccu,"65th pipe rolls back");
  Close(gate.write); Close(signal.read);
  for (auto h : holders) { wait_result(h,PROCESS_EXITED); Close(h); }
  for (u32 i=0;i<6;++i) { Close(quota[i].read); Close(quota[i].write); }
  for (u32 i = 0; i < 22; i++) { held[i] = api(SYS_EVENT_CREATE, 0, 0, 0); require(held[i] > 0, "fill local handles"); }
  require(make(1, &pair) == S_LIMIT && pair.read == 0xccccccccu, "second endpoint allocation rolls back first");
  for (u32 i = 0; i < 22; i++) require(Close(held[i]) == 0, "release handle pressure");
  require(make(257, &pair) == 0, "pipeline capacity");
  ProcessCreateSpec invalid{}; invalid.size = sizeof(invalid); invalid.version = 2;
  invalid.policy = PROCESS_STRICT; invalid.path = (u32)"boot/pipetest.xqtb"; invalid.image_directory = StartDirectory();
  u32 ignored = 0;
  require(CreateProcess(&invalid, &ignored) == S_INVALID, "create version selector required");
  invalid.version = 1; invalid.policy = PROCESS_COMPAT;
  require(CreateProcess(&invalid, &ignored) == S_INVALID, "child cannot select compatibility policy");
  require(start("produce", pair.write, 0, 0) == S_BADHANDLE &&
          start("produce", 0, pair.read, 0) == S_BADHANDLE &&
          start("consume", pair.read, pair.read, 0) == S_BADHANDLE &&
          start("produce", pair.read, pair.write, pair.read) == S_BADHANDLE &&
          start("produce", pair.read, pair.write, 0xffffffffu) == S_BADHANDLE &&
          start("oom-image", pair.read, pair.write, pair.write, "/boot/imageprobe.xqtb") == S_NOMEM &&
          start("produce", 0, pair.write, 0, "/boot/missing.xqtb") == S_NOTFOUND,
          "wrong direction and failed image binding roll back");
  int producer = start("produce", 0, pair.write, 0);
  int consumer = start("consume", pair.read, 0, 0);
  require(producer > 0 && consumer > 0 && Close((int)pair.read) == 0 && Close((int)pair.write) == 0,
          "start both processes before waiting and close parent copies");
  ProcessCompletion r = wait_result(producer, PROCESS_EXITED);
  require(Close(producer) == 0, "close producer completion");
  wait_result(consumer, PROCESS_EXITED);
  require(reported_count(consumer) == 12289 && Close(consumer) == 0, "binary stream exceeds pipe capacity");
  require(make(17, &pair) == 0, "early reader pipeline");
  producer = start("expect-closed", 0, pair.write, 0);
  consumer = start("close-reader", pair.read, 0, 0);
  require(Close((int)pair.read) == 0 && Close((int)pair.write) == 0, "remove parent reader reference");
  wait_result(producer, PROCESS_EXITED); wait_result(consumer, PROCESS_EXITED);
  require(Close(producer) == 0 && Close(consumer) == 0, "early close does not deadlock");
  Pair diagnostic{};
  require(make(3, &pair) == 0 && make(3, &diagnostic) == 0, "separate output pipes");
  producer = start("shared-writer", 0, pair.write, diagnostic.write);
  require(producer > 0 && !Close(pair.write) && !Close(diagnostic.write), "drop parent writers");
  require(waiting(1,pair.read,output,2)==1 && output[0]=='X' && !waiting(1,pair.read,output,1) &&
          waiting(1,diagnostic.read,output,2)==1 && output[0]=='Y' && !waiting(1,diagnostic.read,output,1),
          "independent stdout and stderr through EOF");
  wait_result(producer, PROCESS_EXITED);
  require(!Close(producer) && !Close(pair.read) && !Close(diagnostic.read), "release separate outputs");
  require(make(3, &pair) == 0, "shared stdout stderr pipe");
  producer = start("shared-writer", 0, pair.write, pair.write);
  require(producer > 0 && Close((int)pair.write) == 0, "both role bindings transferred");
  u32 received = 0;
  while (received < 2) {
    int n = waiting(1, pair.read, output + received, 2 - received);
    require(n > 0, "one role close must not truncate the other"); received += (u32)n;
  }
  require(output[0] == 'X' && output[1] == 'Y' && waiting(1, pair.read, output, 1) == 0 &&
          Close((int)pair.read) == 0, "all role references determine EOF");
  r = wait_result(producer, PROCESS_EXITED);
  require(Close(producer) == 0, "close shared-writer completion");
  require(make(257, &pair) == 0, "fault pipeline");
  producer = start("fault-writer", 0, pair.write, 0);
  consumer = start("drain", pair.read, 0, 0);
  require(Close((int)pair.read) == 0 && Close((int)pair.write) == 0, "fault parent copies closed");
  r = wait_result(producer, PROCESS_FAULTED);
  require(r.vector == 6 && Close(producer) == 0, "fault remains typed");
  wait_result(consumer, PROCESS_EXITED);
  require(reported_count(consumer) == 31 && Close(consumer) == 0, "fault closes writer after preserving bytes");
  {
    require(make(1, &pair) == 0 && transfer(0, pair.write, (void*)"p", 1) == 1, "blocked writer setup");
    producer = start("blocked-writer", 0, pair.write, 0);
    require(producer > 0 && Close((int)pair.write) == 0, "blocked child owns last writer");
    ProcessCompletion pending; memset(&pending, 0xcc, sizeof(pending));
    require(ProcessWaitFor(producer, &pending, 3) == WAIT_TIMEOUT && pending.size == 0xccccccccu,
            "wait timeout preserves incomplete result buffer");
    require(TestCancel(producer) == 0, "parent cancellation");
    wait_result(producer, PROCESS_CANCELED);
    require(transfer(1, pair.read, output, 2) == 1 && output[0] == 'p' &&
            transfer(1, pair.read, output, 1) == 0 && Close((int)pair.read) == 0 && Close(producer) == 0,
            "cancellation releases blocked endpoint");
  }
  producer = start("foreign", 0, 0, 0);
  wait_result(producer, PROCESS_EXITED); require(Close(producer) == 0, "unbound ordinary streams remain absent");
  require(make(1, &pair) == 0, "foreign handle setup");
  char foreign[32]; foreign[0] = 'f'; foreign[1] = ':'; number(pair.read, foreign + 2);
  producer = start(foreign, 0, 0, 0);
  wait_result(producer, PROCESS_EXITED);
  require(Close(producer) == 0 && Close((int)pair.read) == 0 && Close((int)pair.write) == 0,
          "foreign handle test releases owner endpoints");
  require(StreamTimeoutExpired(0x20u, 0xfffffff0u, 0x30u) &&
          !StreamTimeoutExpired(0x20u, 0xfffffff0u, 0x31u), "monotonic deadline handles tick wrap");
  require(make(1, &pair) == 0, "runtime wait setup");
  u32 written = 99;
  require(StreamReadFor((int)pair.read, output, 1, 2) == WAIT_TIMEOUT &&
          StreamReady((int)pair.read) == 0 &&
          StreamWriteAllFor((int)pair.write, "ab", 2, 0, &written) == WAIT_TIMEOUT && written == 1,
          "runtime waits are bounded and retain partial progress");
  require(StreamReadFor((int)pair.read, output, 1, 0) == 1 && output[0] == 'a' &&
          StreamReady((int)pair.write) == STREAM_WRITABLE &&
          StreamReadFor((int)pair.read, output, 1, 60001) == S_INVALID &&
          Close((int)pair.read) == 0 && StreamWriteAllFor((int)pair.write, "x", 1, 5, &written) == PEER_CLOSED &&
          !written && Close((int)pair.write) == 0, "runtime errors and readiness");
  require(make(1, &pair) == S_OK, "blocked write-all setup");
  u32 begin = StreamTicks();
  require(StreamWriteAllFor((int)pair.write, "ab", 2, 8, &written) == S_TIMEOUT &&
          written == 1 && StreamTicks() - begin >= 8 &&
          StreamReadFor((int)pair.read, output, 2, 0) == 1 && output[0] == 'a' &&
          Close((int)pair.read) == S_OK && Close((int)pair.write) == S_OK,
          "write-all blocks for the remaining deadline and reports partial progress");
  Log("PIPE SUITE PASS checks="); char text[16]; number(checks, text); Log(text); Log("\n");
  return 0;
}
