#pragma once
#include "shell_commands.h"
namespace disk_usage {
struct Options { u32 first; bool logical; };
inline bool parse(u32 argc,const char* const* argv,Options& out,u32 i=1) {
  out={i,false};
  while (out.first<argc && argv[out.first][0]=='-') {
    const char* arg=argv[out.first++];
    if (shell_equal(arg,"--")) { break; }
    if (!shell_equal(arg,"-b")) { return false; }
    out.logical=true;
  }
  return true;
}
}
