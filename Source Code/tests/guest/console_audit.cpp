// Private boot image only: exercise real conhost cleanup and init supervision.
#include "../../user/platform/services/conhost/device.h"
static int auditReadKey() {
  const int key = ConsoleReadKey();
  if (key == 18) { Exit(99); }
  return key;
}
static int auditCall(u32 op,int handle,void* data,u32 bytes,u32 type,u32 value) {
  if (op==TERM_FEED_INPUT && type==TERM_TEXT && value=='!') { return S_NOMEM; }
  return TerminalCall(op,handle,data,bytes,type,value);
}
#define TerminalCall auditCall
#define ConsoleReadKey auditReadKey
#include "../../user/platform/services/conhost/console_host.cpp"
