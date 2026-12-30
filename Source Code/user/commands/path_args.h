#pragma once
#include "shell_commands.h"

namespace path_args {
enum class Kind : u8 { Copy, Other, Touch, Mkdir, Remove, Rmdir };
inline Kind kind(const char* name) {
  if (shell_equal(name,"cp")) { return Kind::Copy; }
  if (shell_equal(name,"mkdir")) return Kind::Mkdir;
  if (shell_equal(name,"touch")) return Kind::Touch;
  if (shell_equal(name,"rm")) return Kind::Remove;
  if (shell_equal(name,"rmdir")) return Kind::Rmdir;
  return Kind::Other;
}

struct Options {
  u32 first;
  bool parents,recursive;
};
inline bool parse(Kind command,u32 argc,const char* const* argv,Options& out,u32 first=1) {
  out={first,false,false};
  while (out.first<argc) {
    const char* arg=argv[out.first];
    if (arg[0]!='-' || !arg[1]) break;
    ++out.first;
    if (shell_equal(arg,"--")) break;
    if ((command==Kind::Remove || command==Kind::Copy) && shell_equal(arg,"-r")) {
      out.recursive=true;
      continue;
    }
    if (command!=Kind::Mkdir || !shell_equal(arg,"-p")) return false;
    out.parents=true;
  }
  if (command==Kind::Copy) { return argc==out.first+2; }
  return command!=Kind::Other && out.first<argc;
}
}
