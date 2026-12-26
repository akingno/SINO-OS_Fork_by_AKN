#include "sdk.h"

// No ambient directory authority comes with the executable itself.
int main(void) {
  if (StartDirectory() != S_NOTFOUND) return 1;
  int boot = StartBootDirectory();
  if (boot == S_NOTFOUND) {
    static CliInfo cli;
    if (QueryCliInfo(&cli) == S_OK && cli.argc) {
      if (cli.argc != 2 || !streq(cli.bytes, "one") || !streq(cli.bytes + cli.offsets[1], "two") ||
          StreamWrite(cli.out, "hello one two\n", 14) != 14) return 4;
    }
    return 42;
  }
  if (boot <= 0 || api(SYS_DUP, boot, FS_EXECUTE, 0) != S_BADHANDLE ||
      api(SYS_DUP, boot, FS_DELEGATE, 0) != S_BADHANDLE) return 2;
  int reader = api(SYS_DUP, boot, FS_LOOKUP | FS_READ, 0);
  if (reader <= 0 || Close(reader) != S_OK) return 3;
  return 43;
}
