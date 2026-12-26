// Private boot image only: Shell has more resident memory than its OOM command.
#define main realShellMain
#include "../../user/gsh.cpp"
#undef main
int main(int argc,char** argv) {
  const u32 bytes=750u*1024*1024, base=AnonMap(bytes);
  if(AnonMapStatus(base)!=S_OK) return 10;
  for(u32 offset=0;offset<bytes;offset+=4096) *reinterpret_cast<volatile u8*>(base+offset)=1;
  Log("LARGE SHELL READY\n");
  return realShellMain(argc,argv);
}
