// Private boot image only: exercise real conhost cleanup and init supervision.
#include "../../user/platform/services/conhost/device.h"
#include "console_measure.h"
static int auditReadKey() {
  const int key = ConsoleReadKey();
  if (key == 18) { Exit(99); }
  return read_profile::key(key);
}
static int auditCall(u32 op,int handle,void* data,u32 bytes,u32 type,u32 value) {
  if (!read_profile::enabled && op==TERM_FEED_INPUT && type==TERM_TEXT && value=='!') { return S_NOMEM; }
  const int rc=TerminalCall(op,handle,data,bytes,type,value);
  read_profile::observe(op,data,rc);
  return rc;
}
#define TerminalCall auditCall
#define ConsoleSubmit read_profile::submit
#define ConsoleReadKey auditReadKey
#include "../../user/platform/services/conhost/console_host.cpp"
