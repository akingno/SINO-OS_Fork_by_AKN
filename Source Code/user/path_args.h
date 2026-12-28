#pragma once
#include "shell_commands.h"

namespace path_args {
enum class Kind { Other, Touch, Mkdir, Remove, Rmdir };
inline Kind kind(const char* name) {
  if (shell_equal(name,"mkdir")) return Kind::Mkdir;
  if (shell_equal(name,"touch")) return Kind::Touch;
  if (shell_equal(name,"rm")) return Kind::Remove;
  if (shell_equal(name,"rmdir")) return Kind::Rmdir;
  return Kind::Other;
}

struct Options {
  u32 first;
  bool parents;
};
inline bool parse(Kind command,u32 argc,const char* const* argv,Options& out,u32 first=1) {
  out={first,false};
  while (out.first<argc) {
    const char* arg=argv[out.first];
    if (arg[0]!='-' || !arg[1]) break;
    ++out.first;
    if (shell_equal(arg,"--")) break;
    if (command!=Kind::Mkdir || !shell_equal(arg,"-p")) return false;
    out.parents=true;
  }
  return command!=Kind::Other && out.first<argc;
}
}
