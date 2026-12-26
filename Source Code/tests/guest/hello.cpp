#include "sdk.h"

// No ambient directory authority comes with the executable itself.
int main(void) {
  if (StartDirectory() != S_NOTFOUND) return 1;
  int boot = StartBootDirectory();
  if (boot == S_NOTFOUND) return 42;
  if (boot <= 0 || api(SYS_DUP, boot, FS_EXECUTE, 0) != S_BADHANDLE ||
      api(SYS_DUP, boot, FS_DELEGATE, 0) != S_BADHANDLE) return 2;
  int reader = api(SYS_DUP, boot, FS_LOOKUP | FS_READ, 0);
  if (reader <= 0 || Close(reader) != S_OK) return 3;
  return 43;
}
