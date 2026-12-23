#include "process_create.h"
/* Fixed wire tests for Stage C, buildable before the implementation. */
#include "sdk.h"
#define RUN_START 0x134u
#define CLI_INFO 0x135u
#define STREAM_READ 0x136u
#define STREAM_WRITE 0x137u
#define RUN_RESULT 0x138u
#define RUN_READ 0x139u
#define RUN_LIMITS 0x13au
typedef struct {u32 size,version,flags,path,argc,argv_bytes,argv,offsets,input_bytes,input,timeout_ticks,reserved;} Spec;
using Cli = CliInfo;
typedef struct {ProcessCompletion completion;u32 input_bytes,out_bytes,err_bytes,incomplete;} Result;
static Cli cli;
static Result result;
static u8 data[4097],copy_data[4097];
static u32 offsets[16],limits[10];
static char args[1024];
static void require(int ok,const char *why){if(!ok){Log("CLI SELFTEST FAIL: ");Log(why);Log("\n");Exit(1);}}
static int transfer(u32 call,int handle,const void *buffer,u32 bytes){return api(call,handle,(u32)buffer,bytes);}
int main(void){
  if(!streq(Arguments(),"unit")){
    require(api(CLI_INFO,(u32)&cli,sizeof(cli),0)==0 && cli.size==sizeof(cli) &&
            cli.version==CLI_INFO_VERSION && cli.argc<=16 && !cli.reserved,"structured startup");
    require(cli.in>2 && cli.out>2 && cli.err>2 && cli.in!=cli.out,"opaque standard handles");
    require(api(RUN_START,0,0,0)==S_INVALID && api(SYS_SPAWN,0,0,0)==S_INVALID &&
            Read("/home/user/contracts-persist.bin",data,1)==S_DENIED,"no ambient authority");
    const char *mode=cli.argc ? cli.bytes+cli.offsets[0] : "echo";
    CliInfo info;char *argv[17];
    require(CliArguments(&info,argv,17)==(int)cli.argc && !argv[cli.argc] &&
            info.in==cli.in && info.out==cli.out,"SDK argv and handles");
    if(streq(mode,"spin")){for(;;)__asm__ volatile("nop");}
    if(streq(mode,"wait-echo"))Yield(20);
    if(streq(mode,"exit"))return -17;
    if(streq(mode,"args")){
      transfer(STREAM_WRITE,cli.out,&cli.argc,4);
      for(u32 i=0;i<cli.argc;i++){u32 n=strlen(cli.bytes+cli.offsets[i]);transfer(STREAM_WRITE,cli.out,&n,4);transfer(STREAM_WRITE,cli.out,cli.bytes+cli.offsets[i],n);}
      return 0;
    }
    if(streq(mode,"overflow")||streq(mode,"overflow-err")){
      int h=streq(mode,"overflow")?cli.out:cli.err;
      require(transfer(STREAM_WRITE,h,data,4096)==4096,"exact capture bound");
      transfer(STREAM_WRITE,h,data,1);require(0,"overflow must terminate");
    }
    if(streq(mode,"fault")){transfer(STREAM_WRITE,cli.out,"before fault",12);__asm__ volatile("ud2");}
    require(transfer(STREAM_WRITE,cli.out,0,0)==0 && transfer(STREAM_READ,cli.in,0,0)==0,"zero byte operations");
    require(transfer(STREAM_READ,cli.out,data,1)==S_BADHANDLE &&
            transfer(STREAM_WRITE,cli.in,data,1)==S_BADHANDLE,"stream directions");
    require(api(CLI_INFO,USER_BASE,sizeof(cli),0)==S_INVALID &&
            api(CLI_INFO,(u32)&cli,sizeof(cli)-1,0)==S_INVALID,"startup output bounds");
    require(transfer(STREAM_WRITE,cli.out,(void*)0x100000,1)==S_INVALID &&
            transfer(STREAM_READ,cli.in,(void*)USER_BASE,1)==S_INVALID,"stream pointer rights");
    for(;;){int n=StreamRead(cli.in,data,7);require(n>=0,"stdin read");if(!n)break;require(CliWriteAll(cli.out,data,(u32)n)==n,"stdout bytes");}
    require(transfer(STREAM_READ,cli.in,data,1)==0,"repeat EOF");
    const u8 error[4]={'e',0,'r','\n'};require(transfer(STREAM_WRITE,cli.err,(void*)error,4)==4,"separate stderr");
    return 0;
  }
  for (u32 i = 0; i < 257; ++i) { data[i] = (u8)(i * 37 + 11); }
  PipePair input, output, error;
  require(PipeCreate(4096, &input) == S_OK && PipeCreate(4096, &output) == S_OK && PipeCreate(4096, &error) == S_OK, "explicit stdio pipes");
  require(StreamWrite(input.write, data, 257) == 257 && Close(input.write) == S_OK, "input prefix and EOF");
  const char mode[] = "echo"; const u32 offset = 0;
  int handle = TestCreate("/boot/clitest.snx", 1, sizeof(mode), mode, &offset, 0, 0, input.read, output.write, error.write);
  require(handle > 0, "generic child create");
  Close(input.read); Close(output.write); Close(error.write);
  ProcessCompletion done;
  require(ProcessWaitFor(handle, &done, 500) == S_OK && done.reason == PROCESS_EXITED && !done.code, "generic completion");
  require(StreamRead(output.read, copy_data, sizeof(copy_data)) == 257, "pipe output length");
  for (u32 i = 0; i < 257; ++i) { require(copy_data[i] == data[i], "binary pipe data"); }
  require(StreamRead(error.read, copy_data, 4) == 4 && copy_data[0] == 'e' && !copy_data[1] && copy_data[2] == 'r', "separate stderr");
  require(Close(output.read) == S_OK && Close(error.read) == S_OK && Close(handle) == S_OK, "release explicit resources");
  Log("CLI SUITE PASS\n"); return 0;
}
