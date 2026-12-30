// Private boot image only: exercise real conhost cleanup and init supervision.
#include "../../user/platform/services/conhost/device.h"
static int auditReadKey() {
  const int key = ConsoleReadKey();
  if (key == 18) { Exit(99); }
  return key;
}
static int auditFeed(int handle,u32 type,const void* data,u32 bytes,u32 value){
  if(type==TERM_TEXT&&bytes==1&&*(const char*)data=='!'){return S_NOMEM;}
  return TerminalFeed(handle,type,data,bytes,value);
}
#define TerminalFeed auditFeed
#define ConsoleReadKey auditReadKey
#include "../../user/platform/services/conhost/console_host.cpp"
