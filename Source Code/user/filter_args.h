#pragma once
#include "shell_commands.h"

namespace filter_args {
enum class Kind { Other, Cat, Grep, Wc };
inline Kind kind(const char* command) {
  if (shell_equal(command,"cat")) return Kind::Cat;
  if (shell_equal(command,"grep")) return Kind::Grep;
  if (shell_equal(command,"wc")) return Kind::Wc;
  return Kind::Other;
}
inline bool stdinOperand(const char* arg) { return shell_equal(arg,"-"); }
struct Inputs {
  Kind command;
  const char* pattern;
  u32 first, end;
  bool hasFiles() const { return files; }
  bool files;
};
// Both the grant decision and the worker use the same operand boundaries.
inline bool parse(u32 argc, const char* const* argv, Inputs& inputs) {
  if (!argc) return false;
  inputs={kind(argv[0]),nullptr,1,argc,false};
  if (inputs.command==Kind::Other) return false;
  if (argc>1 && argv[1][0]=='-' && argv[1][1]) {
    if (!shell_equal(argv[1],"--")) return false;
    ++inputs.first;
  }
  if (inputs.command==Kind::Grep) {
    if (inputs.first==argc) return false;
    inputs.pattern=argv[inputs.first++];
  }
  for (u32 i=inputs.first;i<argc;++i)
    if (!stdinOperand(argv[i])) inputs.files=true;
  return true;
}
}
