// Included by fstest's file I/O probe. Each mode has a private process.
namespace stream_test {
static_assert(SYS_FILE_STREAM==0x164 && SYS_STREAM_INFO==0x165,"stream ABI numbers");
static int fresh() {
  int f=OpenAtV2(root,"home/user/stream.bin",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_TRUNCATE);
  check(f>0,"create stream file");
  return f;
}
static int derive(int f,u32 mode) {
  int h=FileStream(f,mode);
  check(h>0,"derive file stream");
  return h;
}
static void join_worker(int tid) {
  ThreadResult r{};
  check(tid>0 && !sino::thread::join(tid,&r,1000) && !r.code,"stream worker");
}
static void shared() {
  int f=fresh(), w=derive(f,STREAM_MODE_WRITE), v=api(SYS_DUP,w,FS_WRITE,0);
  check(v>0 && StreamWrite(w,"abcdef",6)==6 && StreamWrite(v,"gh",2)==2,"shared writes");
  int independent=derive(f,STREAM_MODE_WRITE);
  check(StreamWrite(independent,"a\0",2)==2 && StreamWrite(w,"i",1)==1,"independent write cursor");
  int other=open_file("home/user/stream.bin");
  int a=derive(f,STREAM_MODE_READ), b=api(SYS_DUP,a,FS_READ,0), c=derive(other,STREAM_MODE_READ);
  check(b>0 && StreamRead(a,data,2)==2 && StreamRead(b,data+2,2)==2 &&
        FileReadAtV2(f,1,data+4,1)==1 && StreamRead(c,data+5,2)==2 &&
        same(data,"a\0cd\0a\0",7),"positioned and shared reads");
  check(!Close(a) && !Close(f) && !Close(other) && !Close(w) && !Close(v) && !Close(independent),"release sources");
  check(StreamReadBlocking(b,data,64,1)==5 && same(data,"efghi",5) && StreamRead(b,data,1)==0 &&
        StreamReady(b)==STREAM_READABLE,"short read and readable EOF");
  PipePair pair{};
  check(!PipeCreate(16,&pair) && StreamWrite(pair.write,"a\0cdefghi",9)==9 &&
        StreamRead(pair.read,data,9)==9 && StreamRead(c,data+9,7)==7 &&
        same(data+2,data+9,7),"binary pipe and file bytes");
}
static int active, duplicate;
static void* target;
static volatile int started;
static int delayed(void*) {
  started=1;
  return StreamReadBlocking(active,target,4096,1)==S_INVALID ? 0 : 1;
}
static void gate(int f) {
  active=derive(f,STREAM_MODE_READ);
  duplicate=api(SYS_DUP,active,FS_READ,0);
  target=(void*)AnonMap(4096);
  check(!AnonMapStatus((u32)target) && duplicate>0,"gate setup");
  *(u8*)target=0x55;
  check(StreamRead(active,(void*)USER_BASE,4)==S_INVALID,"bad destination");
  Log("STREAM read ready\n");
  int tid=sino::thread::create(delayed);
  check(tid>0,"delayed reader");
  while(!started) Yield(1);
  Yield(3);
  check(!sino::mprotect(target,4096,MemoryProtection::Read) && !Close(active),"revoke during read");
  Log("STREAM revoked\n");
  check(StreamReadBlocking(duplicate,data,4096,1)==4096,"second reader");
  join_worker(tid);
  check(*(u8*)target==0x55 && FileReadAtV2(f,0,cBuffers[0],4096)==4096 &&
        same(data,cBuffers[0],4096) && !AnonUnmap(target),"failed delivery leaves cursor");
}
static int append_worker(void* opaque) {
  int h=(int)opaque;
  char marker=h==active?'A':'B';
  for (int i=0;i<32;++i) {
    char record[2]={marker,(char)i};
    if (StreamWrite(h,record,2)!=2) return 1;
    Yield(0);
  }
  return 0;
}
static void appends() {
  int f=fresh();
  active=derive(f,STREAM_MODE_APPEND);
  int second=derive(f,STREAM_MODE_APPEND);
  int tid=sino::thread::create(append_worker,(void*)active);
  check(tid>0 && !append_worker((void*)second),"append workers");
  join_worker(tid);
  check(FileReadAtV2(f,0,data,129)==128,"append length");
  int counts[2]{};
  for (int i=0;i<128;i+=2) {
    u32 id=data[i]-'A';
    check(id<2 && data[i+1]==counts[id]++,"complete ordered records");
  }
  check(counts[0]==32 && counts[1]==32,"both appenders");
  int source=open_file("home/continuous"), reader=derive(source,STREAM_MODE_READ);
  int n=StreamRead(reader,data,32768);
  check(n>0 && n<32768 && StreamRead(reader,data+n,4096)==S_IO,"disk prefix then error");
  send(data,n);
}
static void rights() {
  int f=fresh(), ro=open_file("home/user/stream.bin"), wo=open_file("home/user/stream.bin",FS_WRITE);
  int stage=FileStageV2(root,"home/user/staged",0,0,FILE_STAGE_EXPECT_ABSENT);
  check(stage>0 && FileStream(stage,STREAM_MODE_WRITE)==S_BADHANDLE &&
        FileStream(root,STREAM_MODE_READ)==S_BADHANDLE && FileStream(ro,STREAM_MODE_APPEND)==S_BADHANDLE &&
        FileStream(wo,STREAM_MODE_READ)==S_BADHANDLE && FileStream(f,0)==S_INVALID,"source rights");
  int w=derive(wo,STREAM_MODE_WRITE);
  StreamInfo info{};
  FileStatV2 s=stat_file(ro);
  check(!QueryStreamInfo(w,&info) && info.type==STREAM_FILE && info.mode==STREAM_MODE_WRITE &&
        info.mount_id==s.mount_id && info.object_key==s.object_key && !info.length &&
        !QueryStreamInfo(cli.out,&info) && info.type==STREAM_PIPE && !info.mount_id,"identity");
  check(StreamRead(w,data,1)==S_BADHANDLE && FileWriteAtV2(w,0,data,1)==S_BADHANDLE &&
        QueryStreamInfo(w,(StreamInfo*)USER_BASE)==S_INVALID &&
        api(SYS_STREAM_INFO,w,(u32)&info,sizeof(info)-1)==S_INVALID &&
        api(SYS_DUP,w,FS_READ,0)==S_BADHANDLE && StreamWrite(w,nullptr,0)==0 &&
        StreamWrite(w,data,65537)==S_INVALID && StreamWrite(w,(void*)1,1)==S_INVALID,"no amplification");
  ProcessCreateSpec child{};
  const char mode[]="c-stream-child";
  u32 offset=0,pid=0;
  child.size=sizeof(child); child.version=1; child.policy=PROCESS_STRICT;
  child.image_directory=root; child.path=(u32)"boot/fstest.xqtb";
  child.argc=1; child.argv=(u32)mode; child.argv_bytes=sizeof(mode); child.offsets=(u32)&offset;
  child.out=w; child.err=ro;
  check(CreateProcess(&child,&pid)==S_BADHANDLE,"rollback file role");
  child.err=w;
  int h=CreateProcess(&child,&pid);
  ProcessCompletion result{};
  check(h>0 && !Close(wo) && !WaitProcess(h,&result,500) && result.reason==PROCESS_EXITED &&
        !result.code && !Close(h),"child file roles");
  check(StreamWrite(w,"Z",1)==1 && !QueryStreamInfo(w,&info) && info.length==3 &&
        FileReadAtV2(f,0,data,4)==3 && same(data,"XYZ",3),"shared output and error position");
  int reader=derive(ro,STREAM_MODE_READ);
  check(StreamWrite(reader,data,1)==S_BADHANDLE && StreamRead(reader,data,sizeof(data))==3 &&
        same(data,"XYZ",3),"full size request and short read");
  int copy=0;
  do { copy=api(SYS_DUP,w,FS_WRITE,0); } while(copy>0);
  check(copy==S_LIMIT && FileStream(f,STREAM_MODE_WRITE)==S_LIMIT && StreamReady(w)==STREAM_WRITABLE,
        "failed derivation retains original references");
  // Leave streams and the unpublished stage to process cleanup.
}
}
static int stream_probe(const char* mode) {
  using namespace stream_test;
  if (streq(mode,"shared")) shared();
  else if (streq(mode,"rights")) rights();
  else if (streq(mode,"append")) appends();
  else {
    int f=open_file("home/continuous");
    if (streq(mode,"gate")) gate(f);
    else if (streq(mode,"memory")) {
      int h=derive(f,STREAM_MODE_READ);
      u32 addr=AnonMap(4096);
      check(!AnonMapStatus(addr) && StreamReadBlocking(h,(void*)addr,4096,1)==4096 &&
            FileReadAtV2(f,0,data,4096)==4096 && same((void*)addr,data,4096),"blocking anonymous recovery");
    } else if (streq(mode,"cancel")) {
      int h=derive(f,STREAM_MODE_READ);
      Log("STREAM read ready\n");
      StreamRead(h,data,16384);
      check(false,"canceled read returned");
    } else check(false,"stream mode");
  }
  return 0;
}
