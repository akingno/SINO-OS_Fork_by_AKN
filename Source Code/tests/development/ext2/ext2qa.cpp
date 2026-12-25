#include "../../../user/sdk.h"
#include "sha256.h"
static CliInfo cli;
static u8 data[65536];
static char names[4096];
static int root;
#ifdef SINO_EXT2_CANDIDATE
#include "../../../user/process_info.h"
#include "../../../user/stream.h"
#include "../../../user/shell_echo.h"
static int put(const char* text){int n=CliWriteAll(cli.out,text,strlen(text));return n<0?n:S_OK;}
#include "../../../user/file_commands.h"
#endif
static bool same(const void* a,const void* b,u32 n){for(u32 i=0;i<n;++i){ if(((const u8*)a)[i]!=((const u8*)b)[i]){ return false; } }return true;}
static DirPageV2 DirectoryPageV2(void* buffer,u32 capacity){DirPageV2 p{sizeof(p),2};p.buffer=(u32)buffer;p.capacity=capacity;return p;}
static void check(bool ok,const char* why){if(!ok){Log("EXT2 QA FAIL: ");Log(why);Log("\n");CliWriteAll(cli.err,why,strlen(why));Exit(1);}}
static void send(const void* p,u32 n){check(CliWriteAll(cli.out,p,n)==(int)n,"capture");}
static FileStatV2 stat_file(int f){FileStatV2 s{};check(FileGetStatV2(f,&s)==S_OK,"stat v2");return s;}
static int open_file(const char* name,u32 rights=FS_READ){int f=OpenAt(root,name,rights,0);check(f>0,"open file");return f;}
static u32 hash_bytes(u32 h,const void* p,u32 n){const u8* b=(const u8*)p;while(n--){ h=(h^*b++)*16777619u; }return h;}
static void basic(){
  // The host supplies raw NUL names from the Linux manifest (including non-UTF8).
  u32 used=0;for(;;){int n=StreamRead(cli.in,names+used,sizeof(names)-used);check(n>=0,"input names");if(!n){ break; }used+=(u32)n;check(used<sizeof(names),"name list capacity");}
  u32 at=0;
  while(at<used){u32 end=at;while(end<used&&names[end]){ ++end; }check(end<used,"terminated path");
    int f=open_file(names+at);FileStatV2 s=stat_file(f);check(s.kind==FILE_REGULAR&&s.readonly,"readonly regular");
    Sha256 hash;u64 position=0;
    while(position<s.length){u32 count=(s.length-position)>sizeof(data)?sizeof(data):(u32)(s.length-position);int n=FileReadAtV2(f,position,data,count);check(n>0&&n<=(int)count,"read progress");hash.add(data,(u32)n);position+=(u32)n;}
    check(FileReadAtV2(f,position,data,1)==0,"EOF");u8 digest[32];hash.finish(digest);send(&s.length,8);send(&s.allocated_bytes,8);send(&s.object_key,8);send(digest,32);Close(f);at=end+1;
  }
  const char* special[]={"link","link60","link900","fifo","device","block-device"};
  for(const char* name : special){ check(OpenAt(root,name,FS_READ,0)==S_NOTSUPPORTED,"special type rejection"); }
}
static void directory(const char* name,u32 capacity){
  int dir=OpenAt(root,name,FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);check(dir>0,"open directory");
  DirPageV2 page=DirectoryPageV2(data,capacity);u32 count=0,sum=0,xor_hash=0,empty=0;
  for(u32 pages=0;;++pages){check(pages<4096,"directory page bound");u64 before=page.cursor;check(DirectoryReadV2(dir,&page)==S_OK,"directory v2");
    sino::directory_v2::Iterator iter;check(iter.reset(page,data,sizeof(data),before)==S_OK,"directory decode");
    sino::directory_v2::EntryView entry;
    while(iter.next(entry)){u32 h=hash_bytes(2166136261u,entry.name,entry.name_bytes);u8 kind=(u8)entry.kind;h=hash_bytes(h,&kind,1);h=hash_bytes(h,&entry.object_key,8);sum+=h;xor_hash^=h;++count;}
    if(!page.count&&!page.done){ ++empty; }
    if(page.done){ break; }
  }
  u32 result[]={count,sum,xor_hash,empty};send(result,sizeof(result));Close(dir);
}
static void directories(){const char* paths[]={".","indexed","gaps"};for(const char* p:paths){directory(p,65536);directory(p,288);}}
static void wide(u32 block){
  int f=open_file("sparse");FileStatV2 s=stat_file(f);check(s.length==5ull*1024*1024*1024+123,"wide size");send(&s.length,8);
  u64 n=block/4,boundaries[]={0,12ull*block,(12+n)*block,(12+n+n*n)*block,4294967296ull,5368709120ull};
  for(u64 boundary:boundaries){u64 offset=boundary>4?boundary-4:0;check(FileReadAtV2(f,offset,data,16)==16,"wide boundary");send(data,16);}
  check(FileReadAtV2(f,1234567,data,32)==32,"hole read");for(u32 i=0;i<32;++i){ check(data[i]==0,"hole zero"); }
  check(FileReadAtV2(f,s.length,data,16)==0,"wide eof");Close(f);
}
static void dispatch(bool audit){
  FileStat old{};DirPage oldpage{};FileIo oldio{};StageSpec oldstage{};CommitInfo oldcommit{};
  int f=open_file("hello");
  check(api(SYS_FILE_STAT,f,(u32)&old,sizeof(old))==S_NOTSUPPORTED,"v1 stat rejection");
  check(api(SYS_DIR_READ,root,(u32)&oldpage,sizeof(oldpage))==S_NOTSUPPORTED,"v1 directory rejection");
  check(api(SYS_FILE_READ_AT,f,(u32)&oldio,sizeof(oldio))==S_NOTSUPPORTED,"v1 io rejection");
  check(api(SYS_FILE_STAGE,root,(u32)&oldstage,sizeof(oldstage))==S_NOTSUPPORTED,"v1 stage rejection");
  check(api(SYS_DIRECTORY_COMMIT,root,(u32)&oldcommit,sizeof(oldcommit))==S_NOTSUPPORTED,"v1 commit rejection");
  int boot=StartBootDirectory();check(boot>0,"legacy boot grant");
  FileStatV2 v2{sizeof(v2),2};check(api(SYS_FILE_STAT,boot,(u32)&v2,sizeof(v2))==S_NOTSUPPORTED,"legacy rejects v2 stat");
  CommitInfoV2 info{sizeof(info),2};info.change=0x1122334455667788ull;CommitInfoV2 saved=info;
  check(api(SYS_DIRECTORY_COMMIT,boot,(u32)&info,sizeof(info))==S_NOTSUPPORTED,"legacy rejects v2 commit");
  check(same(&saved,&info,sizeof(info)),"legacy commit untouched");
  check(RenameAt(root,"hello",boot,"other")==S_CROSSDEV&&RenameAt(boot,"hello",root,"other")==S_CROSSDEV,"mixed rename");
  check(api(SYS_DIRECTORY_COMMIT,root,(u32)&info,sizeof(info))==(audit?S_READONLY:S_BADHANDLE),"directory commit rights");
  if(audit){check(info.published==1&&!info.durable&&info.status==S_READONLY&&info.mount_id&&info.object_key,"readonly commit result");
    int writable=open_file("hello",FS_READ|FS_WRITE);check(FileWriteAtV2(writable,0,"x",1)==S_READONLY,"readonly write");Close(writable);
    check(OpenAt(root,"created",FS_READ|FS_WRITE,OPEN_CREATE)==S_READONLY,"readonly create");
    check(FileStageV2(root,"created",0,0,FILE_STAGE_EXPECT_ABSENT)==S_READONLY,"readonly stage");
    check(RemoveAt(root,"hello",0)==S_READONLY,"readonly remove");
    check(RenameAt(root,"hello",root,"other")==S_READONLY,"readonly rename");
  }else { check(same(&saved,&info,sizeof(info)),"unauthorized commit untouched"); }
  check(FileReadAtV2(f,0,(void*)0x100000,1)==S_INVALID,"bad output pointer");
  check(api(SYS_FILE_STAT,f,USER_BASE,sizeof(FileStatV2))==S_INVALID,"readonly output header");Close(f);
  send("dispatch",8);
}
static void commit_only(bool audit){
  CommitInfoV2 info{sizeof(info),2};info.change=0x1122334455667788ull;CommitInfoV2 saved=info;
  int result=api(SYS_DIRECTORY_COMMIT,root,(u32)&info,sizeof(info));
  check(result==(audit?S_READONLY:S_BADHANDLE),"commit-only status");
  check(audit ? info.published==1&&!info.durable&&info.status==S_READONLY : same(&saved,&info,sizeof(info)),"commit-only result");
  send("commit",6);
}

static void path_pages() {
  u32 base=AnonMap(8192);check(AnonMapStatus(base)==S_OK,"path pages map");
  char* path=(char*)base+4093;memcpy(path,"hello",6);
  int f=OpenAt(root,path,FS_READ,0);check(f>0,"cross-page path");Close(f);
  check(AnonUnmapRange((void*)(base+4096),4096)==S_OK,"path second page unmap");
  path=(char*)base+4090;memcpy(path,"hello",6);
  f=OpenAt(root,path,FS_READ,0);check(f>0,"page-final NUL");Close(f);
  path[5]='x';check(OpenAt(root,path,FS_READ,0)==S_INVALID,"unterminated page path");
  check(AnonUnmap((void*)base)==S_OK,"path pages release");
}
static void failed_opens() {
  Log("EXT2 failed opens before\n");Yield(100);
  for(u32 i=0;i<200;++i){check(OpenAt(root,"missing-file",FS_READ,0)==S_NOTFOUND,"failed open");}
  Log("EXT2 failed opens after\n");Yield(100);send("failed-opens",12);
}
static volatile u32 inFlight,changed;
static int flightHandle;
static void* flightOutput;
static u32 flightRound;
static int replacements[7];
static const char* otherNames[]={"hello","empty","compress-file","two  spaces","alias","中文","continuous"};
static FileStatV2 otherStats[7];
static int alter_flight(void* opaque) {
  Yield(1);check(inFlight==1,"operation must still be in flight");
  if(opaque){
    check((flightRound&1 ? sino::mprotect(flightOutput,65536,MemoryProtection::Read) : AnonUnmap(flightOutput))==S_OK,"withdraw output");
    changed=1;
  }else{
    check(Close(flightHandle)==S_OK,"close in-flight handle");changed=1;
    for(u32 i=0;i<7;++i){replacements[i]=open_file(otherNames[i]);}
    for(u32 i=0;i<7;++i){auto st=stat_file(replacements[i]);check(sino::file_v2::same_file(st,otherStats[i])&&st.length==otherStats[i].length,"replacement identity");}
  }
  return 0;
}
static void join_flight(int tid) {
  ThreadResult result{};check(sino::thread::join(tid,&result,2000)==S_OK&&result.code==0,"flight worker join");
}
static void ready_flight(const char* label,u32 round) {
  char text[12];u32 n=0;if(round>=10){text[n++]=(char)('0'+round/10);}text[n++]=(char)('0'+round%10);text[n++]='\n';text[n]=0;
  Log(label);Log(text);
  // Host arms the existing one-shot ATA delay after this marker. No test syscall.
  Yield(50);changed=0;inFlight=1;
}
static void close_flight() {
  for(u32 i=0;i<7;++i){int f=open_file(otherNames[i]);otherStats[i]=stat_file(f);Close(f);}
  char deep[256]{};u32 at=0;
  for(u32 i=2;i<=40;++i){deep[at++]='d';if(i>=10){deep[at++]=(char)('0'+i/10);}deep[at++]=(char)('0'+i%10);deep[at++]='/';}
  memcpy(deep+at,"leaf",5);
  u8 expected[32];int d=OpenAt(root,"indexed",FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);check(d>0,"directory baseline");
  DirPageV2 baseline=DirectoryPageV2(data,65536);check(DirectoryReadV2(d,&baseline)==S_OK,"directory baseline read");Sha256 hash;hash.add(data,baseline.used);hash.finish(expected);Close(d);
  for(u32 round=0;round<24;++round){
    u32 op=round%3;
    flightHandle=op==0?open_file("continuous"):OpenAt(root,op==1?"indexed":"d1",FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);
    check(flightHandle>0,"flight open");ready_flight("EXT2 close ready ",round);
    int tid=sino::thread::create(alter_flight,nullptr);check(tid>0,"flight worker");
    if(op==0){
      check(FileReadAtV2(flightHandle,0,data,65536)==65536,"read survives close");
      for(u32 sector=0;sector<128;++sector){check(*(u32*)(data+sector*512)==sector,"sector sequence survives close");for(u32 i=4;i<512;++i){check(data[sector*512+i]=='Z',"sector bytes survive close");}}
    }else if(op==1){
      DirPageV2 page=DirectoryPageV2(data,65536);check(DirectoryReadV2(flightHandle,&page)==S_OK&&page.used==baseline.used,"directory survives close");
      Sha256 h;u8 actual[32];h.add(data,page.used);h.finish(actual);check(same(actual,expected,32),"directory contents survive close");
    }else{
      int f=OpenAt(flightHandle,deep,FS_READ,0);check(f>0,"deep open survives close");check(FileReadAtV2(f,0,data,4)==4&&same(data,"deep",4),"deep contents");Close(f);
    }
    check(changed==1,"close occurred during operation");inFlight=0;join_flight(tid);
    for(int f:replacements){check(Close(f)==S_OK,"close replacement");}
  }
  send("close-flight",12);
}
static void output_flight() {
  int file=open_file("continuous");
  for(flightRound=0;flightRound<16;++flightRound){
    u32 address=AnonMap(65536);check(AnonMapStatus(address)==S_OK,"output map");flightOutput=(void*)address;
    for(u32 i=0;i<65536;i+=4096){((volatile u8*)flightOutput)[i]=0;}
    ready_flight("EXT2 output ready ",flightRound);
    int tid=sino::thread::create(alter_flight,(void*)1);check(tid>0,"output worker");
    check(FileReadAtV2(file,0,flightOutput,65536)==S_INVALID,"revalidate withdrawn output");
    check(changed==1,"output withdrawn during read");inFlight=0;join_flight(tid);
    if(flightRound&1){check(AnonUnmap(flightOutput)==S_OK,"readonly output release");}
  }
  Close(file);send("output-flight",13);
}

static void delegation(){
  int dir=OpenAt(root,"indexed",FS_READ|FS_LOOKUP|FS_ENUM|FS_DELEGATE,OPEN_DIRECTORY);check(dir>0,"subdirectory grant");
  int boot=StartBootDirectory();const char args[]="child";u32 offset=0,pid=0;
  ProcessCreateSpec spec{};spec.size=sizeof(spec);spec.version=1;spec.policy=PROCESS_STRICT;spec.image_directory=boot;spec.path=(u32)"ext2qa.snx";
  spec.argc=1;spec.argv_bytes=sizeof(args);spec.argv=(u32)args;spec.offsets=(u32)&offset;spec.directory=dir;spec.directory_rights=FS_LOOKUP|FS_ENUM;
  int noDelegate=OpenAt(root,"indexed",FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);check(noDelegate>0,"nondelegable directory");
  spec.directory=noDelegate;check(CreateProcess(&spec,&pid)==S_BADHANDLE,"missing delegate rejected");Close(noDelegate);
  spec.directory=dir;spec.directory_rights=FS_LOOKUP|FS_WRITE;check(CreateProcess(&spec,&pid)==S_BADHANDLE,"amplification rejected");
  spec.directory_rights=FS_LOOKUP|FS_ENUM;
  int child=CreateProcess(&spec,&pid);check(child>0&&pid,"create delegated child");Close(dir);
  ProcessCompletion done;check(WaitProcess(child,&done,2000)==S_OK&&done.reason==1&&done.code==0,"delegated completion");Close(child);send("delegated",9);
}
static void child(){
  check(OpenAt(root,"../hello",FS_READ,0)==S_BADHANDLE,"attenuated read rights");
  check(OpenAt(root,"..",FS_LOOKUP,OPEN_DIRECTORY)==S_DENIED,"beneath escape");
  check(OpenAt(root,"entry-0000-abcdefghijklmnopqrstuvwxyz",FS_READ,0)==S_BADHANDLE,"child missing read");
  DirPageV2 page=DirectoryPageV2(data,288);check(DirectoryReadV2(root,&page)==S_OK&&page.count,"delegated enum");
}
static void hardlink(){int a=open_file("hello"),b=open_file("alias");FileStatV2 x=stat_file(a),y=stat_file(b);check(sino::file_v2::same_file(x,y),"hardlink identity");send(&x.object_key,8);Close(a);check(FileReadAtV2(b,0,data,14)==14,"other alias alive");Close(b);}

static void c_oom(bool dir) {
  int f=dir?OpenAt(root,"indexed",FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY):open_file("continuous");check(f>0,"C open");
  // Same operation on resident storage gives the expected cursor and byte prefix.
  DirPageV2 reference=DirectoryPageV2(data,65536);
  if(dir){check(DirectoryReadV2(f,&reference)==S_OK,"C reference directory");}
  else{check(FileReadAtV2(f,0,data,65536)==65536,"C reference file");}
  Sha256 h;u8 expected[32],actual[32];h.add(data,dir?reference.used:65536);h.finish(expected);
  u32 allocation=AnonMap(8*1024*1024);check(AnonMapStatus(allocation)==S_OK,"C virtual buffer");
  u32 address=(allocation+0x3fffff)&~0x3fffffu; // Unbacked PDE, distinct from stack/image.
  char hex[9]{};for(u32 i=0;i<8;++i){hex[i]="0123456789abcdef"[(address>>(28-i*4))&15];}
  Log("EXT2 C output page=0x");Log(hex);Log("\n");
  DirPageV2 page=DirectoryPageV2((void*)address,65536);
  if(dir){check(DirectoryReadV2(f,&page)==S_OK,"C OOM directory resume");check(page.cursor==reference.cursor&&page.count==reference.count&&page.used==reference.used,"C cursor exactly once");}
  else{check(FileReadAtV2(f,0,(void*)address,65536)==65536,"C OOM read resume");}
  Sha256 resumed;resumed.add((void*)address,dir?page.used:65536);resumed.finish(actual);check(same(actual,expected,32),"C OOM bytes");
  if(dir){reference.buffer=(u32)data;check(DirectoryReadV2(f,&reference)==S_OK&&DirectoryReadV2(f,&page)==S_OK,"C continuation");check(reference.cursor==page.cursor&&reference.used==page.used&&same(data,(void*)address,page.used),"C next cursor");}
  check(AnonUnmap((void*)allocation)==S_OK,"C buffer cleanup");Close(f);send("oom",3);
}
static volatile u32 cGo;
static int cFile,cDirectory;
static u8 cBuffers[4][65536];
static int c_reader(void* arg) {
  u32 index=(u32)arg;while(!cGo){Yield(1);}
  int n=FileReadAtV2(cFile,0,cBuffers[index],65536);check(n==65536,"C concurrent read");return 0;
}
static int c_deep(void*) {
  while(!cGo){Yield(1);}Yield(1);Log("EXT2 C deep started\n");
  char path[256]{};u32 at=0;for(u32 i=2;i<=40;++i){path[at++]='d';if(i>=10){path[at++]=(char)('0'+i/10);}path[at++]=(char)('0'+i%10);path[at++]='/';}memcpy(path+at,"leaf",5);
  int f=OpenAt(cDirectory,path,FS_READ,0);check(f>0,"C deep open");Close(f);return 0;
}
static void c_cleanup(bool cancel) {
  cFile=open_file("continuous");cDirectory=OpenAt(root,"d1",FS_READ|FS_LOOKUP,OPEN_DIRECTORY);check(cDirectory>0,"C deep directory");
  u32 tids[5];for(u32 i=0;i<4;++i){int tid=sino::thread::create(c_reader,(void*)i);check(tid>0,"C reader create");tids[i]=(u32)tid;}
  int tid=sino::thread::create(c_deep);check(tid>0,"C deep create");tids[4]=(u32)tid;
  Log("EXT2 C tids ");for(u32 t:tids){char hex[10]{};for(u32 i=0;i<8;++i){hex[i]="0123456789abcdef"[(t>>(28-i*4))&15];}hex[8]=' ';Log(hex);}Log("\n");
  Log("EXT2 C cleanup ready\n");Yield(50);cGo=1;Yield(cancel?500:120);
  Log("EXT2 C normal exit\n");Exit(0);
}


static void c_io(bool dir) {
  if(!dir){
    int f=open_file("continuous");check(FileReadAtV2(f,0,data,8192)==512,"C confirmed sector prefix");send(data,512);
    check(FileReadAtV2(f,512,data,8192)==S_IO,"C next file read reports IO");Close(f);
  }else{
    int f=OpenAt(root,"indexed",FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);check(f>0,"C IO directory");
    DirPageV2 page=DirectoryPageV2(data,65536);check(DirectoryReadV2(f,&page)==S_OK&&page.count&&!page.done&&page.cursor==8192,"C safe directory prefix");
    sino::directory_v2::Iterator iter;check(iter.reset(page,data,sizeof(data),0)==S_OK,"C prefix wire");sino::directory_v2::EntryView e;u32 count=0,sum=0,x=0;
    while(iter.next(e)){u32 h=hash_bytes(2166136261u,e.name,e.name_bytes);u8 kind=(u8)e.kind;h=hash_bytes(h,&kind,1);h=hash_bytes(h,&e.object_key,8);++count;sum+=h;x^=h;}
    u32 result[]={count,sum,x};send(result,sizeof(result));send(&page.cursor,8);
    check(DirectoryReadV2(f,&page)==S_IO&&page.cursor==8192,"C next directory read reports IO");Close(f);
  }
}

int main() {
  char* argv[17];
  int argc = CliArguments(&cli, argv, 17);
  check(argc > 0, "arguments"); root = StartDirectory(); check(root > 0, "start directory");
#ifdef SINO_EXT2_CANDIDATE
  if(streq(argv[0],"fixture")){
    for(u32 i=1;i<cli.argc;++i)cli.offsets[i-1]=cli.offsets[i];--cli.argc;
    int result=cli.argc&&streq(cli.bytes+cli.offsets[0],"sync")?S_OK:file_commands::execute(cli);
    if(result==S_OK&&cli.argc&&streq(cli.bytes+cli.offsets[0],"sync")){
      int home=OpenAtV2(root,"home/user",FS_COMMIT,OPEN_DIRECTORY);CommitInfoV2 saved{};result=home<0?home:DirectoryCommitV2(home,&saved);if(home>0)Close(home);if(result==0)put("Home data saved\n");
    }
    if(result<0){char text[16];number(0u-(u32)result,text);put("file error -");put(text);put("\n");}return result<0?1:0;
  }
#endif
  if (streq(argv[0], "child")) { child(); return 0; }
#ifdef SINO_EXT2_CANDIDATE
  { int home=OpenAtV2(root,"home",FS_READ|FS_LOOKUP|FS_ENUM|FS_DELEGATE,OPEN_DIRECTORY);check(home>0,"candidate data root");Close(root);root=home; }
#endif
  check(GrantDirectory("/", FS_READ) == S_DENIED, "strict ambient denial");
  if (streq(argv[0], "c-io-file")) { c_io(false); }
  else if (streq(argv[0], "c-io-dir")) { c_io(true); }
  else if (streq(argv[0], "c-read-anon") || streq(argv[0], "c-read-table")) { c_oom(false); }
  else if (streq(argv[0], "c-dir-anon") || streq(argv[0], "c-dir-table")) { c_oom(true); }
  else if (streq(argv[0], "c-exit")) { c_cleanup(false); }
  else if (streq(argv[0], "c-cancel")) { c_cleanup(true); }
  else if (streq(argv[0], "basic")) { basic(); }
  else if (streq(argv[0], "directory")) { directories(); }
  else if (streq(argv[0], "wide")) {
    check(argc == 2, "block argument");
    u32 block = streq(argv[1], "1024") ? 1024 : streq(argv[1], "2048") ? 2048 : 4096;
    wide(block);
  }
  else if (streq(argv[0], "dispatch")) { path_pages(); dispatch(false); }
  else if (streq(argv[0], "failed-opens")) { failed_opens(); }
  else if (streq(argv[0], "close-flight")) { close_flight(); }
  else if (streq(argv[0], "output-flight")) { output_flight(); }
  else if (streq(argv[0], "audit")) { dispatch(true); }
  else if (streq(argv[0], "ready")) { send("ready", 5); }
  else if (streq(argv[0], "commit-denied")) { commit_only(false); }
  else if (streq(argv[0], "commit-readonly")) { commit_only(true); }
  else if (streq(argv[0], "delegation")) { delegation(); }
  else if (streq(argv[0], "hardlink")) { hardlink(); }
  else { check(false, "mode"); }
  return 0;
}
