#include "../../user/platform/include/sdk.h"
#include "../../src32/lib/sha256.h"
#include "../support/retired-file-wire.h"
static CliInfo cli;
static u8 data[65536];
static char names[4096];
static int root;
#include "../../user/platform/include/process_info.h"
#include "../../user/platform/include/stream.h"
#include "../../user/commands/shell_echo.h"
static int put(const char* text){int n=CliWriteAll(cli.out,text,strlen(text));return n<0?n:S_OK;}
#include "../../user/commands/file_commands.h"
#include "../../user/commands/stream_commands.h"
static bool same(const void* a,const void* b,u32 n){for(u32 i=0;i<n;++i){ if(((const u8*)a)[i]!=((const u8*)b)[i]){ return false; } }return true;}
static DirPageV2 DirectoryPageV2(void* buffer,u32 capacity){DirPageV2 p{sizeof(p),2};p.buffer=(u32)buffer;p.capacity=capacity;return p;}
static void check(bool ok,const char* why){if(!ok){Log("EXT2 QA FAIL: ");Log(why);Log("\n");CliWriteAll(cli.err,why,strlen(why));Exit(1);}}
static void send(const void* p,u32 n){check(CliWriteAll(cli.out,p,n)==(int)n,"capture");}
static FileStatV2 stat_file(int f){FileStatV2 s{};check(FileGetStatV2(f,&s)==S_OK,"stat v2");return s;}
static int open_file(const char* name,u32 rights=FS_READ){int f=OpenAt(root,name,rights,0);check(f>0,"open file");return f;}
static u32 hash_bytes(u32 h,const void* p,u32 n){const u8* b=(const u8*)p;while(n--){ h=(h^*b++)*16777619u; }return h;}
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
  u32 tids[5];for(u32 i=0;i<4;++i){int tid=pavonis::thread::create(c_reader,(void*)i);check(tid>0,"C reader create");tids[i]=(u32)tid;}
  int tid=pavonis::thread::create(c_deep);check(tid>0,"C deep create");tids[4]=(u32)tid;
  Log("EXT2 C tids ");for(u32 t:tids){char hex[10]{};for(u32 i=0;i<8;++i){hex[i]="0123456789abcdef"[(t>>(28-i*4))&15];}hex[8]=' ';Log(hex);}Log("\n");
  Log("EXT2 C cleanup ready\n");cGo=1;Yield(cancel?500:120);
  Log("EXT2 C normal exit\n");Exit(0);
}


static void grouped_file_io() {
  int f=open_file("continuous");
  check(FileReadAtV2(f,0,data,8192)==S_IO,"first group failed");
  check(FileReadAtV2(f,8192,data,16384)==8192,"only first group confirmed");
  send(data,8192);
  check(FileReadAtV2(f,16384,data,8192)==S_IO,"failed group not cached");
  // Even the good part of the incomplete fill must be fetched again.
  check(FileReadAtV2(f,8192,data,8192)==8192,"refetch confirmed group");
  Close(f);
}
static void c_io(bool dir) {
  if(!dir){
    int f=open_file("continuous");check(FileReadAtV2(f,0,data,8192)==512,"C confirmed sector prefix");send(data,512);
    check(FileReadAtV2(f,512,data,8192)==S_IO,"C next file read reports IO");Close(f);
  }else{
    int f=OpenAt(root,"indexed",FS_READ|FS_LOOKUP|FS_ENUM,OPEN_DIRECTORY);check(f>0,"C IO directory");
    DirPageV2 page=DirectoryPageV2(data,65536);check(DirectoryReadV2(f,&page)==S_OK&&page.count&&!page.done&&page.cursor==8192,"C safe directory prefix");
    pavonis::directory_v2::Iterator iter;check(iter.reset(page,data,sizeof(data),0)==S_OK,"C prefix wire");pavonis::directory_v2::EntryView e;u32 count=0,sum=0,x=0;
    while(iter.next(e)){u32 h=hash_bytes(2166136261u,e.name,e.name_bytes);u8 kind=(u8)e.kind;h=hash_bytes(h,&kind,1);h=hash_bytes(h,&e.object_key,8);++count;sum+=h;x^=h;}
    u32 result[]={count,sum,x};send(result,sizeof(result));send(&page.cursor,8);
    check(DirectoryReadV2(f,&page)==S_IO&&page.cursor==8192,"C next directory read reports IO");Close(f);
  }
}

#include "file_stream_probe.h"
#include "stream_path_probe.h"
int file_io_probe() {
  char* argv[17];
  int argc = CliArguments(&cli, argv, 17);
  check(argc > 0, "arguments");
  if (streq(argv[0],"c-stream-forward")) return path_probe::forward();
  if (streq(argv[0],"c-stream-fail")) return path_probe::fail_sink();
  if (streq(argv[0],"c-stream-run")) return path_probe::asymmetric(argc>1);
  if (streq(argv[0],"c-stream-measure")) return path_probe::measure(argc,argv);
  if (streq(argv[0],"c-stream-child"))
    return StreamWrite(cli.out,"X",1)==1 && !Close(cli.out) && StreamWrite(cli.err,"Y",1)==1 ? 0 : 1;
  root = StartDirectory(); check(root > 0, "start directory");
  if (streq(argv[0],"c-stream-chain")) return path_probe::chain();
  if (argc==1 && strlen(argv[0])>=9 && same(argv[0],"c-stream-",9)) return stream_probe(argv[0]+9);
  if(streq(argv[0],"fixture")){
    const CommandView args{cli.argc-1,cli.out,argv+1};
    if (args.argc>=2 && (streq(argv[1],"write-text") || streq(argv[1],"append-text"))) {
      const bool append=streq(argv[1],"append-text");
      const int bytes=shell_echo(argv+3,args.argc-2,(char*)data,sizeof(data));
      if (bytes<0) return 1;
      file_commands::Handle file(OpenAtV2(root,argv[2],FS_WRITE,OPEN_CREATE|(append?0:OPEN_TRUNCATE)));
      if (file.value<0) return 1;
      file_commands::Handle stream(FileStream(file.value,append?STREAM_MODE_APPEND:STREAM_MODE_WRITE));
      return stream.value>0 && StreamWriteAll(stream.value,data,(u32)bytes)==S_OK ? 0 : 1;
    }
    const bool sync=args.argc && streq(argv[1],"sync");
    int result=sync ? S_OK : args.argc && streq(argv[1],"cat") ?
      stream_commands::execute(args,cli.in) : file_commands::execute(args);
    if(sync){
      int home=OpenAtV2(root,"home/user",FS_COMMIT,OPEN_DIRECTORY);CommitInfoV2 saved{};result=home<0?home:DirectoryCommitV2(home,&saved);if(home>0)Close(home);if(result==0)put("Home data saved\n");
    }
    if (result==file_commands::Partial || result==listing::Full) return 1;
    if(result==file_commands::NotAFileCommand){result=S_INVALID;}
    if(result<0){char text[16];number(0u-(u32)result,text);put("file error -");put(text);put("\n");}return result<0?1:0;
  }
  { int home=OpenAtV2(root,"home",FS_READ|FS_LOOKUP|FS_ENUM|FS_DELEGATE,OPEN_DIRECTORY);check(home>0,"candidate data root");Close(root);root=home; }
  check(GrantDirectory("/", FS_READ) == S_DENIED, "strict ambient denial");
  if (streq(argv[0], "c-io-group")) { grouped_file_io(); }
  else if (streq(argv[0], "c-io-file")) { c_io(false); }
  else if (streq(argv[0], "c-io-dir")) { c_io(true); }
  else if (streq(argv[0], "c-read-anon") || streq(argv[0], "c-read-table")) { c_oom(false); }
  else if (streq(argv[0], "c-dir-anon") || streq(argv[0], "c-dir-table")) { c_oom(true); }
  else if (streq(argv[0], "c-exit")) { c_cleanup(false); }
  else if (streq(argv[0], "c-cancel")) { c_cleanup(true); }
  else { check(false, "mode"); }
  return 0;
}
