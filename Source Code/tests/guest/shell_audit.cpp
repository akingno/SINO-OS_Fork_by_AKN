// Private boot image only: Shell has more resident memory than its OOM command.
#define main realShellMain
#include "../../user/shell/pvsh.cpp"
#undef main
int main(int argc,char** argv) {
  int fixture=Open("/apps/bg.xqtb",FS_READ);
  if (fixture>0) {
    Close(fixture);
    static CliInfo io;
    if (QueryCliInfo(&io)) return 12;
    ProcessCreateSpec spec{}; u32 pid=0;
    spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
    spec.job=PROCESS_NEW_JOB; spec.image_directory=FS_AT_CWD;
    spec.path=(u32)"/apps/bg.xqtb"; spec.out=io.out;
    const char* av[]={"fixture","noise"};
    int h=CreateProcessVector(&spec,&pid,2,av);
    if (h<0 || ContinueJob(pid,0)) return 13;
    Close(h);
    return realShellMain(argc,argv);
  }
  const u32 bytes=750u*1024*1024, base=AnonMap(bytes);
  if(AnonMapStatus(base)!=S_OK) return 10;
  for(u32 offset=0;offset<bytes;offset+=4096) *reinterpret_cast<volatile u8*>(base+offset)=1;
  Log("LARGE SHELL READY\n");
  return realShellMain(argc,argv);
}
