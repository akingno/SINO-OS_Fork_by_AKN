// Private ISO only: exercise real conhost cleanup and init supervision.
#include "sdk.h"
static int auditReadKey() {
  const int key = ConsoleReadKey();
  if (key == 18) { Exit(99); }
  return key;
}
#define ConsoleReadKey auditReadKey
#include "../../user/console_host.cpp"
