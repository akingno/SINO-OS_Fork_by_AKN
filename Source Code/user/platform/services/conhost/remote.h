#pragma once
#include "../../../../src32/remote_wire.h"
#include "../../include/replacement.h"
#include "../../include/stream.h"

// Only the kernel-launched console owner can use the four transport calls.
// One worker, one transaction. Never share editor or local terminal state.
namespace remote {
using namespace wire;
static Packet in,reply;
static u8 raw[2102],input[512];
static u32 pos,used,have,lastByte,request,started;
static u64 session;
static bool escaped,inside,waitingHello;
constexpr u32 limit=1048576;
static bool elapsed(u32 then,u32 ticks) { return StreamTicks()-then>=ticks; }
static bool next() {
  if(have && elapsed(lastByte,200)) inside=false;
  if(pos==used) {
    int n=api(SYS_CONSOLE,(u32)ConsoleOp::RemoteReceive,(u32)input,sizeof(input));
    if(n<0) inside=false;
    if(n<=0) return false;
    pos=0; used=n;
  }
  lastByte=StreamTicks();
  while(pos<used) {
    u8 c=input[pos++];
    if(c==126) {
      bool valid=inside && !escaped && have>=26 && in.version==1 && have==26u+in.length;
      inside=true; escaped=false; have=0;
      if(valid) {
        u32 sum;
        memcpy(&sum,in.body+in.length,4);
        if(sum==crc(0,&in,22+in.length)) return true;
      }
    } else if(inside) {
      if(escaped) {
        if(c!=94 && c!=93) { inside=false;continue; }
        c^=32; escaped=false;
      } else if(c==125) {escaped=true;continue;}
      if(have==sizeof(in)) inside=false;
      else ((u8*)&in)[have++]=c;
    }
  }
  return false;
}
static bool send(u8 type,u32 seq,const void* data,u32 n,u16 flags=0) {
  reply.version=1; reply.type=type; reply.flags=flags;
  reply.session=session; reply.id=request; reply.seq=seq; reply.length=n;
  if(n && data!=reply.body) memcpy(reply.body,data,n);
  u32 bytes=encode(reply,raw),begin=StreamTicks();
  do {
    int rc=api(SYS_CONSOLE,(u32)ConsoleOp::RemoteTransmit,(u32)raw,bytes);
    if(rc) return rc==(int)bytes;
    Yield(1);
  } while(!elapsed(begin,300));
  return false;
}
static bool hello() {
  return in.type==Hello && in.session && !in.flags && !in.id && !in.seq && !in.length;
}
static bool writable() {return api(SYS_CONSOLE,(u32)ConsoleOp::WorkspaceStatus,0,0)==0;}
static void handshake() {
  if(session!=in.session) {session=in.session; request=0;}
  int n=api(SYS_CONSOLE,(u32)ConsoleOp::RemoteBuildSize,0,0);
  if(n<=0 || n>128 || api(SYS_CONSOLE,(u32)ConsoleOp::RemoteBuildId,(u32)reply.body,n))return;
  bool rw=writable();
  const char* vol=rw?"36801d74b8454b93a92f39c96308216a":"readonly";
  memcpy(reply.body+n,vol,strlen(vol)+1);
  u32 bytes=n+strlen(vol)+1;
  memcpy(reply.body+bytes,&limit,4);
  send(Ready,0,reply.body,bytes+4,rw?7:3);
}
static bool interrupted() {
  if(hello()) {waitingHello=true;return true;}
  return in.session==session && in.id==request && in.type==Cancel && !in.flags && !in.length;
}
struct Handle {
  int h=0;
  void close(){if(h>0)Close(h);h=0;}
  ~Handle(){close();}
};
struct Job {
  Handle term,child,readers[3],writers[3];
  int start() {
    term.h=TerminalCreate(80,25);
    if(term.h<0)return term.h;
    for(int i=0;i<3;i++) {
      PipePair p{};
      int rc=PipeCreate(PIPE_DEFAULT_BYTES,&p);
      if(rc<0)return rc;
      readers[i].h=p.read; writers[i].h=p.write;
    }
    writers[0].close();
    ProcessCreateSpec spec{};
    spec.size=sizeof(spec);spec.version=1;spec.policy=PROCESS_STRICT;
    spec.image_directory=spec.directory=directory;spec.directory_rights=FS_RIGHTS;
    spec.path=(u32)"boot/pvsh.xqtb";spec.control=term.h;
    spec.in=readers[0].h;spec.out=writers[1].h;spec.err=writers[2].h;
    u32 pid;
    const char* argv[]={"remote-once",(char*)in.body};
    child.h=CreateProcessVector(&spec,&pid,2,argv);
    readers[0].close();writers[1].close();writers[2].close();
    return child.h<0?child.h:0;
  }
  void run() {
    ProcessCompletion done{};
    int rc=start();
    u32 seq=0,count[2]{},kept[2]{};
    bool complete=false,eof[2]{};
    while(!rc && !(complete && eof[0] && eof[1])) {
      if(elapsed(started,3000)) {rc=S_TIMEOUT;break;}
      if(next() && interrupted()) {rc=S_INTERRUPTED;break;}
      if(!complete) {
        int status=GetProcessResult(child.h,&done);
        if(!status) complete=true;
        else if(status!=S_AGAIN){rc=status;break;}
      }
      bool work=false;
      for(int i=0;i<2;i++) {
        if(eof[i])continue;
        int n=StreamRead(readers[i+1].h,reply.body,1024);
        if(n==S_AGAIN) continue;
        if(n<0){rc=n;break;}
        if(!n){eof[i]=true;continue;}
        work=true;
        count[i]+=n;
        u32 bytes=65536-kept[i];
        if(bytes>(u32)n) bytes=n;
        if(bytes && !send(i?Err:Out,seq++,reply.body,bytes)){rc=S_IO;break;}
        kept[i]+=bytes;
      }
      if(!work) Yield(1);
    }
    term.close(); // Cancels only this fresh session, including unfinished jobs.
    u32 result[]={(u32)rc,done.reason,(u32)done.code,count[0],count[1]};
    send(Done,seq,result,sizeof(result),(count[0]!=kept[0])|((count[1]!=kept[1])<<1));
  }
};

#include "remote_file.inc"
#include "install.inc"

static int worker(void*) {
  for(;;) {
    if(!waitingHello && !next()){Yield(1);continue;}
    waitingHello=false;
    if(hello()) {handshake();continue;}
    if(!session || in.session!=session || !in.id)continue;
    if(in.id<=request || in.seq) {
      u32 old=request;request=in.id;send(Reject,in.seq,nullptr,0);request=old;continue;
    }
    request=in.id; started=StreamTicks();
    if (deployment::dispatch()) { continue; }
    if(in.type==Command && !in.flags && in.length && in.length<1024) {
      in.body[in.length]=0;
      if(strlen((char*)in.body)==in.length) {Job{}.run();continue;}
    }
    if((in.type==Get && !in.flags) || (in.type==Put && in.flags<=1)) {
      Transfer{}.run();continue;
    }
    send(Reject,0,nullptr,0);
  }
}
}
