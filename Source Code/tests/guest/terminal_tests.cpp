#include "process_create.h"
#include "stream.h"
#include "handle_fixture.h"
typedef struct {u32 op,handle,buffer,bytes,value,extra;} Request;
static int call(u32 op,u32 h,const void* b,u32 n,u32 v,u32 x){Request r={op,h,(u32)b,n,v,x};return api(0x14a,(u32)&r,24,0);}
static void check(int ok,const char* why){if(!ok){Log("TERMINAL SELFTEST FAIL: ");Log(why);Log("\n");Exit(1);}}
static u8 bytes[256];
static u8 large[TERMINAL_IO_MAX];
static u32 info[9];
static int start(const char* mode,int control){return TestSpawn("/boot/termtest.xqtb",mode,control);}
static int replacement;
static u32 leader;
static int submit_replacement(void*) {
  Yield(8); // Reader/writer must enter its blocking operation first.
  ProcessCreateSpec spec{};
  spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
  spec.image_directory=StartDirectory(); spec.path=(u32)"boot/spin.xqtb"; spec.job=PROCESS_NEW_JOB;
  int h=CreateProcess(&spec,&leader);
  check(h>0 && ContinueJob(leader,PROCESS_FOREGROUND)==S_OK,"replace foreground");
  __atomic_store_n(&replacement,h,__ATOMIC_RELEASE);
  return 0;
}
static void finish_replacement() {
  int h=__atomic_load_n(&replacement,__ATOMIC_ACQUIRE);
  if (!h) return;
  ProcessCompletion result{};
  check(ManageProcess(leader)==S_OK && WaitJob(h,&result,300)==S_OK &&
        result.reason==PROCESS_CANCELED && Close(h)==S_OK,"cancel only replacement");
}
static void fresh_session(int& control) {
  check(Close(control)==S_OK,"close previous root session");
  control=TerminalCreate(100,30); check(control>0,"new root session");
}
static void done(int h,u32 reason){ProcessCompletion r;check(ProcessWaitFor(h,&r,600)==0&&r.reason==reason&&!r.code,"typed child result");check(Close(h)==0,"close observer");}
#include "terminal_sdk_tests.h"
static void uaccess_terminal_test(void) {
  memset(bytes, 0, sizeof(bytes)); // Earlier cases leave their output here.
  const u32 base = AnonMap(4096);
  check(AnonMapStatus(base) == S_OK, "terminal test page");
  auto* edge = (u8*)base;
  u8* tail = edge + 4092;
  check(api(SYS_TERMINAL, (u32)tail, sizeof(Request), 0) == S_INVALID,
        "bad outer terminal request stops before dispatch");
  const u32 offset = 0;
  check(TestCreate("/boot/termtest.xqtb", 1, 8, tail, &offset) == S_INVALID,
        "bad nested argv cannot start a process");
  int control = call(TERM_CREATE, 0, 0, 0, 80, 25);
  int child = start("uaccess-child",control);
  check(control > 0 && child > 0,
        "terminal probe foreground");
  memset(tail, 0x78, 4);
  check(call(TERM_INFO, control, tail, sizeof(TerminalInfo), 0, 0) == S_INVALID &&
        tail[0] == 0x78, "terminal info bad tail preserves output");
  check(call(TERM_DRAIN, control, tail, 8, 0, 0) == S_INVALID,
        "terminal drain rejects bad destination");
  u32 begin = StreamTicks();
  int n;
  while ((n = call(TERM_DRAIN, control, bytes, 4, 0, 0)) == S_AGAIN &&
         StreamTicks() - begin < 100) Yield(1);
  check(n == 4 && streq((const char*)bytes, "okay"), "valid drain reads the whole queued output");
  check(call(TERM_FEED, control, tail, 8, TERM_TEXT, 0) == S_INVALID &&
        call(TERM_FEED, control, "data", 4, TERM_TEXT, 0) == S_OK,
        "bad nested feed cannot enqueue its mapped prefix");
  done(child, PROCESS_EXITED);
  check(Close(control) == S_OK, "terminal control released");
  check(AnonUnmap(edge) == S_OK, "release terminal test page");
}
static int uaccess_terminal_child(int term) {
  const u32 base = AnonMap(4096);
  check(AnonMapStatus(base) == S_OK, "terminal child test page");
  auto* edge = (u8*)base;
  u8* tail = edge + 4092;
  tail[0] = 0xa7;
  check(StreamWrite(term, "okay", 4) == 4, "terminal child ready");
  u32 begin = StreamTicks();
  while (!(StreamReady(term) & STREAM_READABLE) && StreamTicks() - begin < 100)
    Yield(1);
  check(StreamRead(term, tail, 8) == S_INVALID && tail[0] == 0xa7 &&
        StreamRead(term, bytes, 4) == 4 && streq((const char*)bytes, "data") &&
        StreamRead(term, bytes, 1) == S_AGAIN,
        "bad terminal read preserves input and invalid feed enqueues nothing");
  check(AnonUnmap(edge) == S_OK, "release terminal child test page");
  return 0;
}
static int blocking_read(int term, void* out, u32 length, u32 timeout) {
  return call(TERM_READ, term, out, length, TERM_READ_BLOCK, timeout);
}
static TerminalRequest wait_request;
static volatile int wait_entered, wait_done, wait_status;
static int read_worker(void*) {
  wait_entered = 1;
  wait_status = api(SYS_TERMINAL, (u32)&wait_request, sizeof(wait_request), 0);
  wait_done = 1;
  return S_OK;
}
static void start_worker(int (*entry)(void*), void* argument) {
  check(pavonis::thread::create(entry, argument, ThreadCreateFlags::Detached) > 0,
        "start terminal waiter");
  u32 start = StreamTicks();
  while (!wait_entered && StreamTicks() - start < 30) Yield(1);
  Yield(4);
  check(wait_entered && !wait_done, "terminal waiter stays blocked");
}
static void start_wait_worker(TerminalRequest request) {
  wait_request = request;
  start_worker(read_worker, nullptr);
}
static void start_read_worker(int term, void* out) {
  start_wait_worker({TERM_READ, (u32)term, (u32)out, 4, TERM_READ_BLOCK, 0});
}
static int read_worker_result(void) {
  u32 start = StreamTicks();
  while (!wait_done && StreamTicks() - start < 100) Yield(1);
  check(wait_done, "terminal waiter finishes");
  return wait_status;
}
struct WriteArgs {
  int terminal;
  const void* source;
};
static int write_worker(void* argument) {
  const auto& request = *static_cast<const WriteArgs*>(argument);
  wait_entered = 1;
  wait_status = StreamWriteBlocking(request.terminal, request.source, 2, 0);
  wait_done = 1;
  return S_OK;
}
static void writing_child(int term, const char* mode) {
  const bool timeout = streq(mode, "timeout");
  const bool unmap = streq(mode, "unmap");
  memset(bytes, 'a', sizeof(bytes));
  if (streq(mode,"raw")) {
    memset(large,'a',sizeof(large));
    check(StreamWrite(term,large,4097)==4096,"generic output takes only terminal prefix");
  } else for (u32 remaining = timeout ? 4095 : 4096; remaining;) {
    const u32 chunk = remaining < sizeof(bytes) ? remaining : sizeof(bytes);
    check(TerminalWrite(term, bytes, chunk) == (int)chunk, "fill terminal output");
    remaining -= chunk;
  }

  WriteArgs invalidated{term, nullptr};
  if (unmap) {
    const u32 address = AnonMap(4096);
    check(AnonMapStatus(address) == S_OK, "map writer source");
    auto* source = (char*)address;
    source[0] = 'x';
    source[1] = 'x';
    invalidated.source = source;
    start_worker(write_worker, &invalidated);
    check(AnonUnmap(source) == S_OK, "unmap source while writer is parked");
  }
  check(TerminalMode(term, TERM_ECHO) == S_OK, "publish output-full checkpoint");
  u32 written;
  if (streq(mode, "raw")) {
    check(StreamWriteAllFor(term, "ABCD", 4, 200, &written) == S_OK && written == 4,
          "write all resumes from the accepted suffix");
  } else if (unmap) {
    large[0]='O'; large[1]='K';
    check(StreamWriteBlocking(term, large, 65536, 100) == 2 && read_worker_result() == S_INVALID,
          "invalidated writer hands available space to the next writer");
  } else if (timeout) {
    const u32 begin = StreamTicks();
    check(StreamWriteAllFor(term, "AB", 2, 10, &written) == S_TIMEOUT && written == 1 &&
          StreamTicks() - begin >= 10 && StreamWriteFor(term, "B", 1, 0) == S_TIMEOUT,
          "terminal write timeout retains partial progress and zero makes one attempt");
  } else {
    const int expected = streq(mode, "foreground") ? S_DENIED : S_CLOSED;
    check(StreamWriteBlocking(term, "x", 1, 0) == expected,
          "terminal state change resolves a parked writer");
  }
}
static void drain_written_output(int control, const char* suffix) {
  const u32 prefix = 4096 - strlen(suffix);
  for (u32 offset = 0; offset < 4096; offset += sizeof(bytes)) {
    check(TerminalDrain(control, bytes, sizeof(bytes)) == (int)sizeof(bytes), "drain remaining output");
    for (u32 i = 0; i < sizeof(bytes); ++i) {
      const u32 position = offset + i;
      check(bytes[i] == (position < prefix ? 'a' : suffix[position - prefix]),
            "terminal output preserves byte order");
    }
  }
  check(TerminalDrain(control, bytes, 1) == S_AGAIN, "no duplicate output");
}
static void writing_parent(const char* mode) {
  char arguments[32];
  copy(arguments, "w:");
  copy(arguments + 2, mode);
  int control = TerminalCreate(80, 25);
  const int child = start(arguments,control);
  check(control > 0 && child > 0,
        "attach blocking terminal writer");
  TerminalInfo info;
  const u32 begin = StreamTicks();
  do {
    check(TerminalGetInfo(control, &info) == S_OK, "read writer checkpoint");
    if (info.mode == TERM_ECHO) {
      break;
    }
    Yield(1);
  } while (StreamTicks() - begin < 100);
  check(info.mode == TERM_ECHO, "writer filled terminal output");
  Yield(4);

  const char* suffix = nullptr;
  if (streq(mode, "raw") || streq(mode, "unmap")) {
    ProcessCompletion pending;
    check(GetProcessResult(child, &pending) == S_AGAIN && TerminalDrain(control, bytes, 2) == 2 &&
          bytes[0] == 'a' && bytes[1] == 'a', "first drain releases two output bytes");
    if (streq(mode, "raw")) {
      Yield(4);
      check(GetProcessResult(child, &pending) == S_AGAIN && TerminalDrain(control, bytes, 2) == 2 &&
            bytes[0] == 'a' && bytes[1] == 'a', "second drain releases remaining output space");
      suffix = "ABCD";
    } else {
      suffix = "OK";
    }
  } else if (streq(mode, "hangup")) {
    check(TerminalFeed(control, TERM_HANGUP, nullptr, 0, 0) == S_OK, "hang up blocked writer");
  } else if (streq(mode, "controller")) {
    check(Close(control) == S_OK, "close controller while writer waits");
    control = 0;
  } else if (!streq(mode, "foreground")) {
    suffix = "A";
  }
  done(child, (streq(mode, "hangup") || streq(mode, "controller")) ? PROCESS_CANCELED : PROCESS_EXITED);
  if (suffix) {
    drain_written_output(control, suffix);
  }
  check(!control || Close(control) == S_OK, "release writer controller");
}
static void blocking_child(int term, const char* mode) {
  if (streq(mode, "snapshot") || streq(mode, "unmap") || streq(mode, "local-close")) {
    if (streq(mode, "unmap")) {
      const u32 address = AnonMap(4096);
      check(address >= USER_DYNAMIC_BASE && address < USER_DYNAMIC_END, "map read output");
      start_read_worker(term, (void*)address);
      check(AnonUnmap((void*)address) == S_OK, "unmap read output while blocked");
    } else {
      start_read_worker(term, bytes);
    }
    if (streq(mode, "snapshot")) {
      wait_request.buffer = USER_BASE;
      wait_request.op = TERM_WRITE;
    } else if (streq(mode, "local-close")) {
      int duplicate = api(SYS_DUP, term, 1, 0);
      check(duplicate > 0 && Close(term) == S_OK, "close exact client handle");
      int replacement = handle_fixture::duplicateIntoClosedSlot(duplicate, 1, (u32)term);
      check(replacement > 0 && replacement != term &&
            read_worker_result() == S_BADHANDLE && Close(replacement) == S_OK,
            "reused client slot does not redirect waiter");
      term = duplicate;
    }
    check(TerminalWrite(term, "wait", 4) == 4, "worker checkpoint");
    if (streq(mode, "snapshot"))
      check(read_worker_result() == 4 && streq((const char*)bytes, "data"), "retry uses captured request");
    if (streq(mode, "unmap"))
      check(read_worker_result() == S_INVALID && TerminalRead(term, bytes, 4) == 4 &&
            streq((const char*)bytes, "data"), "invalid retry output leaves input queued");
    return;
  }

  if (streq(mode, "canonical") || streq(mode, "eof"))
    check(TerminalMode(term, TERM_LINE) == S_OK, "canonical mode without echo");
  check(TerminalRead(term, bytes, 1) == S_AGAIN, "legacy read returns immediately when empty");
  if (streq(mode, "raw")) {
    start_read_worker(term, bytes);
  } else if (streq(mode, "eof") || streq(mode, "hangup") ||
             streq(mode, "controller") || streq(mode, "foreground")) {
    start_wait_worker({TERM_WAIT_INPUT, (u32)term, 0, 0, 0, 0});
  }
  check(TerminalWrite(term, "wait", 4) == 4, "reader checkpoint");
  if (streq(mode, "raw") || streq(mode, "sdk-read")) {
    int status;
    if (streq(mode, "raw")) {
      TerminalEvent event;
      check(TerminalWaitInput(term, 100) == S_OK &&
            TerminalNextEvent(term, &event) == S_OK && event.type == TERM_RESIZE &&
            !wait_done && TerminalRead(term, bytes, 1) == S_AGAIN,
            "pure event wakes input waiter while byte read remains pending");
      check(TerminalWrite(term, "size", 4) == 4, "event checkpoint");
      status = read_worker_result();
    } else {
      status = StreamReadFor(term, large, 65536, 200);
      if (status==3) memcpy(bytes,large,3);
    }
    check(status == 3 && bytes[0] == 'a' &&
          bytes[1] == 0 && bytes[2] == 'b', "feed wakes reader with raw binary input");
  } else if (streq(mode, "canonical")) {
    check(blocking_read(term, bytes, 4, 0) == 3 &&
          streq((const char*)bytes, "xy\n"), "newline wakes reader with canonical line");
  } else if (streq(mode, "eof")) {
    check(blocking_read(term, bytes, 4, 0) == 4 && streq((const char*)bytes, "tail") &&
          blocking_read(term, bytes, 4, 0) == 0, "EOF commits pending input and then reads zero");
    check(read_worker_result() == S_OK, "EOF also wakes combined input wait");
  } else if (streq(mode, "hangup") || streq(mode, "controller")) {
    check(blocking_read(term, bytes, 1, 0) == S_CLOSED, "session closure wakes blocked reader");
    if (streq(mode, "hangup")) {
      TerminalEvent event;
      check(read_worker_result() == S_OK && TerminalNextEvent(term, &event) == S_OK &&
            event.type == TERM_HANGUP && TerminalWaitInput(term, 1) == S_CLOSED,
            "hangup wakes input wait and preserves the queued event");
    } else {
      check(read_worker_result() == S_CLOSED, "controller close wakes input wait");
    }
  } else if (streq(mode, "foreground")) {
    check(blocking_read(term, bytes, 1, 0) == S_DENIED, "foreground switch revokes blocked read");
    check(read_worker_result() == S_DENIED, "foreground switch also revokes input wait");
  } else if (streq(mode, "timeout")) {
    bytes[0] = 0xa7;
    u32 start = StreamTicks();
    check(blocking_read(term, bytes, 1, 10) == S_TIMEOUT && StreamTicks() - start >= 10 &&
          bytes[0] == 0xa7 && TerminalRead(term, bytes, 1) == S_AGAIN, "timeout preserves output and session");
    start = StreamTicks();
    check(TerminalWaitInput(term, 10) == S_TIMEOUT && StreamTicks() - start >= 10,
          "empty input wait respects its deadline");
  } else if (streq(mode, "wire")) {
    check(StreamRead(term,large,4097)==S_AGAIN && StreamRead(term,large,65536)==S_AGAIN &&
          StreamRead(term,large,65537)==S_INVALID && StreamWrite(term,large,65537)==S_INVALID &&
          StreamReadBlocking(term,(void*)USER_BASE,65536,1)==S_INVALID &&
          StreamWriteBlocking(term,(void*)1,4097,1)==S_INVALID &&
          TerminalWrite(term,large,4097)==S_INVALID,"generic versus native limits");
    int prefix=StreamWriteBlocking(term,large,65536,100);
    check(prefix==4092 || prefix==4096,"generic output short count after checkpoint");
    check(blocking_read(term, 0, 0, 0) == 0 &&
          blocking_read(term, bytes, 4097, 1) == S_INVALID &&
          blocking_read(term, bytes, 1, STREAM_WAIT_MAX + 1) == S_INVALID &&
          blocking_read(term, (void*)USER_BASE, 1, 1) == S_INVALID &&
          call(TERM_READ, term, bytes, 1, 0, 1) == S_INVALID &&
          call(TERM_READ, term, bytes, 1, 2, 0) == S_INVALID &&
          call(TERM_WRITE, term, bytes, 1, TERM_READ_BLOCK, 0) == S_INVALID,
          "only flagged reads accept timeout with valid handle and buffer");
    check(TerminalWaitInput(term, STREAM_WAIT_MAX + 1) == S_INVALID &&
          call(TERM_WAIT_INPUT, term, bytes, 0, 0, 1) == S_INVALID &&
          call(TERM_WAIT_INPUT, term, 0, 1, 0, 1) == S_INVALID &&
          call(TERM_WAIT_INPUT, term, 0, 0, 1, 1) == S_INVALID,
          "input wait accepts a timeout and no reserved fields");
  } else {
    check(0, "unknown terminal blocking case");
  }
}
static int blocking_parent(const char* args) {
  const char* mode = args + 2;
  int control = TerminalCreate(80, 25), child = start(args,control);
  check(control > 0 && child > 0, "attach blocking terminal child");
  int result;
  u32 begin = StreamTicks();
  while ((result = TerminalDrain(control, bytes, 4)) == S_AGAIN && StreamTicks() - begin < 100) Yield(1);
  check(result == 4 && streq((const char*)bytes, "wait"), "terminal child reached read checkpoint");
  Yield(4);

  if (streq(mode, "raw") || streq(mode, "sdk-read")) {
    if (streq(mode, "raw")) {
      check(TerminalResize(control,1,100,30) == S_OK,
            "publish event without readable bytes");
      begin = StreamTicks();
      while ((result = TerminalDrain(control, bytes, 4)) == S_AGAIN &&
             StreamTicks() - begin < 100) Yield(1);
      check(result == 4 && streq((const char*)bytes, "size"), "combined wait woke on resize");
    }
    check(TerminalFeed(control, TERM_TEXT, "a\0b", 3, 0) == S_OK, "feed raw bytes");
  } else if (streq(mode, "canonical") || streq(mode, "eof")) {
    int eof = streq(mode, "eof");
    check(TerminalFeed(control, TERM_TEXT, eof ? "tail" : "xy", eof ? 4 : 2, 0) == S_OK,
          "feed partial canonical line");
    Yield(4);
    ProcessCompletion pending;
    check(GetProcessResult(child, &pending) == S_AGAIN, "partial line does not finish a read");
    check((eof ? TerminalFeed(control, TERM_EOF, 0, 0, 0) :
                 TerminalFeed(control, TERM_TEXT, "\n", 1, 0)) == S_OK, "commit canonical input");
  } else if (streq(mode, "hangup")) {
    check(TerminalFeed(control, TERM_HANGUP, 0, 0, 0) == S_OK, "hang up session");
  } else if (streq(mode, "controller")) {
    int duplicate = api(SYS_DUP, control, 1, 0);
    check(duplicate > 0 && Close(control) == S_OK, "close one controller reference");
    Yield(4);
    ProcessCompletion pending;
    check(GetProcessResult(child, &pending) == S_AGAIN && Close(duplicate) == S_OK, "last controller reference hangs up");
    control = 0;
  } else if (streq(mode, "snapshot") || streq(mode, "unmap")) {
    check(TerminalFeed(control, TERM_TEXT, "data", 4, 0) == S_OK, "feed pending worker read");
  } else if (streq(mode, "wire")) {
    check(blocking_read(control, bytes, 1, 1) == S_BADHANDLE, "controller cannot read as a client");
    check(TerminalWaitInput(control, 1) == S_BADHANDLE, "controller cannot wait as a client");
  }
  done(child, (streq(mode, "hangup") || streq(mode, "controller")) ? PROCESS_CANCELED : PROCESS_EXITED);
  check(!control || Close(control) == S_OK, "release controller");
  if (streq(mode, "raw") || streq(mode, "unmap") || streq(mode, "hangup") ||
      streq(mode, "controller") || streq(mode, "foreground") || streq(mode, "timeout")) {
    writing_parent(mode);
  }
  Log("TERMINAL BLOCK PASS\n");
  return 0;
}
int main(void){
 StartInfo startInfo{}; check(QueryStartInfo(&startInfo) == S_OK, "startup policy");
 if(startInfo.policy == PROCESS_COMPAT && Arguments()[0]=='b' && Arguments()[1]==':') return blocking_parent(Arguments());
 if(!streq(Arguments(),"suite")){
  CliInfo cli;check(QueryCliInfo(&cli)==0,"cli");int t;
  u32 begin=StreamTicks();while((t=call(2,0,0,0,0,0))==S_NOTFOUND && StreamTicks()-begin<100)Yield(1);
  check(t>0,"explicit terminal attachment");
  for (u32 op=12; op<=16; ++op)
    check(call(op,t,nullptr,0,0,0)==S_INVALID,"retired broker operation");
  const char* mode=cli.bytes+cli.offsets[0];
  if (streq(mode,"capture")) {
    TerminalInfo info{};
    check(!TerminalGetInfo(t,&info) && TerminalCall(TERM_FOREGROUND_MODE,t,nullptr,0,TERM_CAPTURE,info.input_epoch)==S_INVALID,"reject standalone capture");
    while (!(StreamReady(t)&STREAM_EOF)) { Yield(1); }
    pavonis::terminal::Screen s;
    check(!s.enter(cli.in,cli.out,true),"capture prefeed");
    for (u32 i=0;i<3;i++) {
      pavonis::terminal::Event e{};
      check(!s.next(e) && e.value==(i<2?'a'+i:4u),"prefeed order");
    }
    check(call(TERM_WRITE,t,"!",1,0,0)==1,"prefeed ready");
    for (;;) { Yield(1); }
  }
  if (streq(mode,"output-full") || streq(mode,"output-order")) {
    return screen_tests::outputRoot(t,cli.out,streq(mode,"output-full"));
  }
  if (streq(mode,"fragment")) { return call(TERM_WRITE,t,"\033[3",3,0,0)==3 ? 0 : 1; }
  if (streq(mode,"bg-byte")) { return call(TERM_WRITE,t,"B",1,0,0)==1 ? 0 : 1; }
  if (streq(mode,"sdk-input") || streq(mode,"sdk-close"))
    return screen_tests::child(t,cli,streq(mode,"sdk-close"));
  check(call(6,t,0,0,TERM_PROCESSED,0)==0,"raw bytes with processed control keys");
  check(call(1,0,0,0,80,25)==S_DENIED&&call(6,t,0,0,8,0)==S_INVALID,"client cannot acquire control or invalid mode");
  if(streq(mode,"b:foreground") || streq(mode,"w:foreground") || streq(mode,"background")) {
    check(pavonis::thread::create(submit_replacement,nullptr,ThreadCreateFlags::Detached)>0,"replacement submitter");
  }
  if(mode[0]=='b' && mode[1]==':'){blocking_child(t,mode+2);finish_replacement();return 0;}
  if(mode[0]=='w' && mode[1]==':'){writing_child(t,mode+2);finish_replacement();return 0;}
  if(streq(mode,"uaccess-child"))return uaccess_terminal_child(t);
  if(streq(mode,"flood")){
   for(u32 i=0;i<256;i++)bytes[i]=(u8)i;
   for(int i=0;i<16;i++)check(call(8,t,bytes,256,0,0)==256,"bounded output fill");
   check(call(8,t,bytes,1,0,0)==S_AGAIN,"nonblocking output backpressure");return 0;
  }
  check((StreamReady(t)&STREAM_WRITABLE)&&StreamWriteFor(t,"ready",5,10)==5,"shared stream terminal output");
  if(streq(mode,"hangup")||streq(mode,"lost-controller")){
   int status;begin=StreamTicks();while((status=call(7,t,bytes,1,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);
   check(status==S_CLOSED,"hangup differs from EOF");
   status=call(10,t,info,16,0,0);
   check(streq(mode,"hangup")?(status==0&&info[0]==4):status==S_CLOSED,"typed hangup or controller loss");return 0;
  }
  if(streq(mode,"fault")){__asm__ volatile("ud2");}
  if(streq(mode,"spin")){for(;;)Yield(1);}
  if(streq(mode,"background")){for(int i=0;i<20;i++)Yield(1);check(call(7,t,bytes,1,0,0)==S_DENIED,"background cannot steal input");finish_replacement();return 0;}
  int n=StreamReadFor(t,bytes,16,100);
  check(n==3&&bytes[0]=='a'&&!bytes[1]&&bytes[2]=='b',"raw binary input");
  check(call(6,t,0,0,3,0)==0,"restore line echo");
  check(call(8,t,"line",4,0,0)==4,"line checkpoint");
  begin=StreamTicks();while((n=call(7,t,bytes,16,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);
  check(n==3&&bytes[0]=='x'&&bytes[1]=='z'&&bytes[2]=='\n',"canonical commit and backspace");
  begin=StreamTicks();while((n=call(10,t,info,16,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);
  check(n==0&&info[0]==6&&info[2]==100&&info[3]==30,"typed resize");
  begin=StreamTicks();while((n=call(7,t,bytes,1,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);
  check(n==0,"EOF distinct from hangup");return 0;
 }
 int a=call(1,0,0,0,80,25),b=call(1,0,0,0,40,20);
 check(a>0&&b>0,"session creation");
 int third=TerminalCreate(90,31), fourth=TerminalCreate(91,32);
 check(third>0 && fourth>0 && !Close(third),"remove middle session");
 int newControl=TerminalCreate(92,33);
 check(newControl>0 && call(5,third,info,sizeof(info),0,0)==S_BADHANDLE,"retired control");
 check(!call(5,fourth,info,sizeof(info),0,0) && info[2]==91 && info[3]==32,"independent dimensions");
 check(!call(5,newControl,info,sizeof(info),0,0) && info[2]==92,"replacement session");
 check(call(TERM_FEED_INPUT,newControl,nullptr,info[7]+1,TERM_TEXT,'x')==S_CHANGED,"obsolete input");
 check(!TerminalResize(newControl,1,160,50) && !TerminalResize(newControl,2,92,33) &&
       TerminalResize(newControl,1,80,25)==S_CHANGED &&
       !call(5,newControl,info,sizeof(info),0,0) && info[8]==3 && info[2]==92,
       "layout ABA and stale resize");
 check(!Close(fourth) && !Close(newControl),"extra session cleanup");
 check(call(99,0,0,0,0,0)==S_INVALID&&call(TERM_RETIRED_FOREGROUND,a,0,0,0,0)==S_INVALID&&call(4,a,0,0,99,0)==S_INVALID,"unknown or retired operation and unknown event rejected before state checks");
 check(call(5,a,info,sizeof(info),0,0)==0&&info[0]==sizeof(info)&&info[1]==2&&info[2]==80&&info[3]==25&&info[4]==7,"default mode size");
 check(call(5,a,(void*)USER_BASE,32,0,0)==S_INVALID&&call(5,a,info,31,0,0)==S_INVALID&&call(4,a,0,0,6,0)==S_INVALID,"query memory and resize validation");
 check(call(7,a,bytes,1,0,0)==S_BADHANDLE,"controller cannot impersonate program");
 check(call(4,a,bytes,257,1,0)==S_INVALID,"input bound");
 int p = start("echo",a);
 check(p > 0, "launch foreground target");
 u32 begin=StreamTicks();int n;while((n=call(9,a,bytes,5,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);
 check(n==5,"raw checkpoint");check(call(9,b,bytes,5,0,0)==S_AGAIN,"session output isolation");
 check(call(4,a,"a\0b",3,1,0)==0,"raw input feed");
 begin=StreamTicks();while((n=call(9,a,bytes,4,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);check(n==4,"line checkpoint");
 check(call(4,a,"xy\bz\n",5,1,0)==0&&TerminalResize(a,1,100,30)==0&&call(4,a,0,0,3,0)==0,"canonical resize EOF input");
 ProcessCompletion previous;
 check(ProcessWaitFor(p, &previous, 600) == S_OK &&
       previous.reason == PROCESS_EXITED && !previous.code,
       "foreground target completes");
 check(call(5,a,info,sizeof(info),0,0)==0&&info[4]==7&&!info[5],"exit restores mode and foreground");
 call(9,a,bytes,256,0,0);
 fresh_session(a);
 int replacement = start("fault",a);
 check(replacement > 0 && Close(p) == S_OK, "new session root after the first target completes");
 done(replacement, PROCESS_FAULTED);
 check(call(5,a,info,sizeof(info),0,0)==0&&info[4]==7&&!info[5],"fault restores mode");call(9,a,bytes,256,0,0);
 fresh_session(a); p=start("spin",a);check(p>0,"bound cancel target");
 begin=StreamTicks();while((n=call(9,a,bytes,5,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);check(n==5,"raw special key checkpoint");
 for(int i=0;i<64;i++)check(call(4,a,0,0,2,32u+(u32)i)==0,"bounded key events");
 check(call(4,a,0,0,2,9)==S_AGAIN&&TerminalResize(a,1,120,40)==S_AGAIN&&call(5,a,info,sizeof(info),0,0)==0&&info[2]==100,"event backpressure preserves size");
 check(call(4,a,0,0,5,0)==0,"session Ctrl C authority");done(p,PROCESS_CANCELED);
 check(call(5,a,info,sizeof(info),0,0)==0&&!info[5]&&info[4]==7,"cancel resets session");
 fresh_session(a); int old=start("background",a);check(old>0,"bound root before job");
 begin=StreamTicks();while((n=call(9,a,bytes,5,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);check(n==5,"background ready");
 done(old,PROCESS_EXITED);
 call(9,a,bytes,256,0,0);
 fresh_session(a); p=start("flood",a);check(p>0,"bound output pressure target");done(p,PROCESS_EXITED);
 for(int j=0;j<16;j++){check(call(9,a,bytes,256,0,0)==256,"output drain");for(u32 i=0;i<256;i++)check(bytes[i]==(u8)i,"output byte integrity");}
 fresh_session(a); p=start("hangup",a);check(p>0,"bound hangup target");
 begin=StreamTicks();while((n=call(9,a,bytes,5,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);check(n==5,"hangup ready");
 check(call(4,a,0,0,4,0)==0,"controller hangup");done(p,PROCESS_CANCELED);
 check(Close(a)==0,"closed session cleanup");
 p=start("lost-controller",b);check(p>0,"bound controller loss target");
 begin=StreamTicks();while((n=call(9,b,bytes,5,0,0))==S_AGAIN&&StreamTicks()-begin<100)Yield(1);check(n==5&&Close(b)==0,"last controller close");done(p,PROCESS_CANCELED);
 uaccess_terminal_test();
 screen_tests::exercise();
 screen_tests::live();
 a=TerminalCreate(80,25);
 p=start("capture",a);
 check(p>0 && !TerminalFeed(a,TERM_TEXT,"ab",2,0) && !TerminalFeed(a,TERM_EOF,nullptr,0,0),"feed before capture");
 begin=StreamTicks();
 do {
   n=TerminalDrain(a,bytes,256);
   if (n>0 && bytes[n-1]=='!') { break; }
   check(StreamTicks()-begin<300,"capture timeout"); Yield(1);
 } while (true);
 check(!TerminalFeed(a,TERM_CANCEL,nullptr,0,0),"explicit cancel");
 done(p,PROCESS_CANCELED);
 check(!Close(a),"close capture");
 screen_tests::boundaries();
 Log("TERMINAL SUITE PASS\n");return 0;
}
