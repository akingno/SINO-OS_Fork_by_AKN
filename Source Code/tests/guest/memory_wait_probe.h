#include "process_create.h"
#ifndef SINO_MEMORY_WAIT_PROBE_H
#define SINO_MEMORY_WAIT_PROBE_H
// Included explicitly by reclaim_probe.cpp; shares its checked allocation helpers.
namespace memorywait {
struct Call {
  int handle;
  void* output;
  u32 kind, timeout;
  volatile u32 entered, done;
  int status;
  u32 begin, elapsed;
};
Call calls[2];
int run(void* raw) {
  auto& c = *(Call*)raw;
  c.entered = 1;
  c.begin = StreamTicks();
  if (c.kind == 1) { c.status = WaitProcess(c.handle, (ProcessCompletion*)c.output, c.timeout); }
  else if (c.kind == 2) { c.status = sino::thread::join(c.handle, (ThreadResult*)c.output, c.timeout); }
  else if (c.kind == 3) { c.status = TerminalCall(TERM_READ, c.handle, c.output, 1, TERM_READ_BLOCK, c.timeout); }
  else if (c.kind == 4) {
#ifdef SINO_EXT2_CANDIDATE
    c.status=api(SYS_DIR_READ,c.handle,(u32)c.output,sizeof(DirPageV2));
#else
    c.status=DirectoryRead(c.handle,(DirPage*)c.output);
#endif
  }
  else if (c.kind == 5) { u32 pid; c.status = CreateProcess((const ProcessCreateSpec*)c.output, &pid); }
  else if (c.kind == 6) { c.status = api(SYS_RECVFROM, c.handle, (u32)c.output, 0); }
  else { c.status = StreamReadBlocking(c.handle, c.output, 1, c.timeout); }
  c.elapsed = StreamTicks() - c.begin;
  c.done = 1;
  return 0;
}
void start(u32 i, int handle, void* output, u32 kind = 0, u32 timeout = 200) {
  calls[i] = {handle, output, kind, timeout};
  require(sino::thread::create(run, &calls[i], ThreadCreateFlags::Detached) > 0, "memory waiter thread");
  const u32 begin = StreamTicks();
  while (!calls[i].entered) { require(StreamTicks() - begin < 100, "waiter entered"); Yield(0); }
}
void finished(u32 i, int status) {
  const u32 begin = StreamTicks();
  while (!calls[i].done) { require(StreamTicks() - begin < 300, "memory waiter completion"); Yield(0); }
  require(calls[i].status == status, "memory wait result");
  Yield(1); // Allow the detached thread's exit syscall to release its stack.
}
void* buffer(bool resident) {
  void* p = (void*)reserve(1);
  if (resident) { *(volatile u8*)p = 0; }
  return p;
}
void remap(void* p) {
  require(AnonUnmap(p) == S_OK, "remove original wait buffer");
  require((void*)reserve(1) == p, "replace wait buffer at same address");
}
int pipe(const char* mode) {
  PipePair pair;
  require(PipeCreate(4, &pair) == S_OK, "memory wait pipe");
  const bool retry = streq(mode, "wait-retry") || streq(mode, "wait-timeout");
  void* p = streq(mode, "wait-table") ? (void*)reserveInNewPageTable() : buffer(retry);
  void* allocation = streq(mode, "wait-table") ? (void*)USER_DYNAMIC_BASE : p;
  start(0, pair.read, p, 0, streq(mode, "wait-timeout") ? 12 : 200);
  if (retry) {
    remap(p);
    static char other;
    if (streq(mode, "wait-retry")) {
      start(1, pair.read, &other);
      require(StreamWrite(pair.write, "q", 1) == 1, "notify first reader");
      finished(1, 1);
      require(other == 'q' && !calls[0].done, "OOM reader hands its ticket to the next reader");
      require(StreamWrite(pair.write, "z", 1) == 1, "wake original reader after recovery");
    } else {
      Yield(5);
      require(StreamWrite(pair.write, "q", 1) == 1 && StreamRead(pair.read, &other, 1) == 1,
              "notification loses condition before retry");
    }
  } else if (streq(mode, "wait-unmap")) {
    require(AnonUnmap(p) == S_OK, "remove buffer during memory substage");
    finished(0, S_INVALID);
    require(Close(pair.read) == S_OK && Close(pair.write) == S_OK, "unmapped memory wait cleanup");
    return 0;
  } else if (streq(mode, "wait-peer-close")) {
    require(Close(pair.write) == S_OK, "close last writer during memory wait");
    finished(0, 0);
    require(Close(pair.read) == S_OK && AnonUnmap(p) == S_OK, "EOF finishes without allocating output");
    return 0;
  } else if (streq(mode, "wait-close")) {
    const int duplicate = api(SYS_DUP, pair.read, 1, 0);
    require(duplicate > 0 && Close(pair.read) == S_OK, "close original handle while duplicate retains object");
    finished(0, S_BADHANDLE);
    require(Close(duplicate) == S_OK && Close(pair.write) == S_OK && AnonUnmap(p) == S_OK,
            "close observer and reservation cleanup");
    return 0;
  } else if (streq(mode, "wait-cancel")) {
    Log("MEMORY WAIT CANCEL ACTIVE\n");
    Exit(42); // Retire the process while its other thread owns a memory request.
  } else {
    require(StreamWrite(pair.write, "z", 1) == 1, "supply initial memory waiter");
  }
  if (streq(mode, "wait-timeout")) {
    finished(0, S_TIMEOUT);
    require(calls[0].elapsed >= 12 && calls[0].elapsed < 16, "OOM retry preserves absolute deadline");
  } else {
    finished(0, 1);
    require(*(u8*)p == 'z', "retry delivers exactly the current byte");
  }
  require(Close(pair.read) == S_OK && Close(pair.write) == S_OK && AnonUnmap(allocation) == S_OK,
          "pipe memory wait cleanup");
  return 0;
}
int completion() {
  int child = startGroupChild("wait-child");
  void* p = buffer(false);
  start(0, child, p, 1);
  require(TestCancel(child) == S_OK, "complete child during memory wait");
  finished(0, S_OK);
  const auto* result = (ProcessCompletion*)p;
  require(result->reason == PROCESS_CANCELED && result->pid &&
          Close(child) == S_OK && AnonUnmap(p) == S_OK, "typed completion after OOM");
  return 0;
}
int gated(void* gate) {
  require(sino::event::wait((int)gate) == S_OK, "join target gate");
  return 73;
}
int join(bool timeout) {
  int gate = sino::event::create();
  int target = sino::thread::create(gated, (void*)gate);
  require(gate > 0 && target > 0, "memory join target");
  void* p = buffer(false);
  start(0, target, p, 2, timeout ? 5 : 200);
  ThreadResult other;
  require(sino::thread::query(target, &other) == S_BUSY && sino::thread::detach(target) == S_BUSY,
          "join claim survives initial prepare OOM");
  if (timeout) {
    finished(0, S_TIMEOUT);
    require(sino::thread::detach(target) == S_OK, "join timeout releases consumer claim");
    require(sino::event::set(gate, true) == S_OK, "release detached join target");
    Yield(2);
    require(Close(gate) == S_OK && AnonUnmap(p) == S_OK, "timed join cleanup");
    return 0;
  }
  require(sino::event::set(gate, true) == S_OK, "finish join target");
  finished(0, S_OK);
  require(((ThreadResult*)p)->code == 73 && sino::thread::query(target, &other) == S_BADHANDLE,
          "join record consumed exactly once after successful copy");
  require(Close(gate) == S_OK && AnonUnmap(p) == S_OK, "join memory wait cleanup");
  return 0;
}
int terminalChild(bool hard) {
  int term;
  const u32 begin = StreamTicks();
  while ((term = TerminalCurrent()) <= 0) { require(StreamTicks() - begin < 100, "terminal attachment"); Yield(1); }
  void* p = buffer(false);
  Log("MEMORY WAIT TERMINAL READY\n");
  // Observe the parent's EOF before faulting the output page. A hard OOM can
  // finish immediately; it must not race the parent's two input operations.
  for(;;){TerminalEvent event{};int status=TerminalNextEvent(term,&event);
    require(status==S_OK||status==S_AGAIN,"terminal input handshake");
    if(status==S_OK&&event.type==TERM_EOF){break;}
    require(StreamTicks()-begin<200,"terminal EOF handshake deadline");Yield(1);
  }
  const int result = TerminalCall(TERM_READ, term, p, 1, TERM_READ_BLOCK, 0);
  require(hard ? result == S_NOMEM : result == 1 && *(u8*)p == 't',
          "saved terminal request resumes after OOM");
  require(Close(term) == S_OK && AnonUnmap(p) == S_OK, "terminal child cleanup");
  return 0;
}
int terminalParent() {
  for (int hard = 0; hard < 2; ++hard) {
    const int control = TerminalCreate(80, 25);
    const int child = startGroupChild(hard ? "wait-terminal-hard" : "wait-terminal", control);
    require(control > 0 && child > 0, "terminal memory wait attach");
    require(TerminalFeed(control, TERM_TEXT, "t\n", 2, 0) == S_OK &&
            TerminalFeed(control, TERM_EOF, nullptr, 0, 0) == S_OK, "terminal input plus EOF broadcast");
    ProcessCompletion out;
    require(ProcessWaitFor(child, &out, 200) == S_OK && out.reason == PROCESS_EXITED &&
            !out.code, "terminal memory wait child result");
    require(Close(child) == S_OK && Close(control) == S_OK, "terminal memory wait release");
  }
  return 0;
}
// Each call checks its first buffer, then sleeps for the page of the second.
// Unmapping the first meanwhile must fail the call, not fault in the kernel.
int buffers(const char* mode) {
  void* first = buffer(true);
  void* second = buffer(false);
  int handle = 0;
  if (streq(mode, "wait-buffers-dir")) {
    handle = GrantDirectory("/boot", FS_LOOKUP | FS_ENUM);
    require(handle > 0, "directory for a two-buffer call");
#ifdef SINO_EXT2_CANDIDATE
    *(DirPageV2*)first={sizeof(DirPageV2),2};((DirPageV2*)first)->buffer=(u32)second;((DirPageV2*)first)->capacity=280;
#else
    *(DirPage*)first = {0, 0, (u32)second, 1, 0, 0};
#endif
    start(0, handle, first, 4);
  } else if (streq(mode, "wait-buffers-run")) {
    static ProcessCreateSpec spec;
    spec = {}; spec.size = sizeof(spec); spec.version = 1; spec.policy = PROCESS_STRICT;
    spec.image_directory = StartBootDirectory(); spec.path = (u32)"reclaim.snx";
    spec.argc = 1; spec.argv_bytes = 1; spec.offsets = (u32)first; spec.argv = (u32)second;
    start(0, 0, &spec, 5);
  } else {
    const SockAddress self = {NET_LOOPBACK, 4600, 2};
    handle = socket(NET_UDP);
    require(handle > 0 && bind(handle, self.port) == S_OK && sendto(handle, "q", 1, &self) == 1,
            "queued datagram for a two-buffer call");
    *(SockMessage*)first = {(u32)second, 1, {0, 0, 0}};
    start(0, handle, first, 6);
  }
  require(AnonUnmap(first) == S_OK, "remove the checked buffer while the later page is pending");
  finished(0, S_INVALID);
  if (streq(mode, "wait-buffers-net")) {
    char data = 0;
    SockAddress from;
    require(select_one(handle, 1, 100) > 0 && recvfrom(handle, &data, 1, &from) == 1 && data == 'q',
            "rejected receive keeps the datagram");
  }
  require((!handle || Close(handle) == S_OK) && AnonUnmap(second) == S_OK, "two-buffer call cleanup");
  return 0;
}
int main(const char* mode) {
  if (streq(mode, "wait-child")) { hold(); }
  int result;
  if (streq(mode, "wait-completion")) { result = completion(); }
  else if (streq(mode, "wait-join") || streq(mode, "wait-join-timeout")) { result = join(streq(mode, "wait-join-timeout")); }
  else if (streq(mode, "wait-terminal") || streq(mode, "wait-terminal-hard")) {
    result = terminalChild(streq(mode, "wait-terminal-hard"));
  }
  else if (streq(mode, "wait-terminal-parent")) { result = terminalParent(); }
  else if (streq(mode, "wait-buffers-dir") || streq(mode, "wait-buffers-run") || streq(mode, "wait-buffers-net")) {
    result = buffers(mode);
  }
  else { result = pipe(mode); }
  Log("MEMORY WAIT PASS "); Log(mode); Log("\n");
  return result;
}
}
#endif
