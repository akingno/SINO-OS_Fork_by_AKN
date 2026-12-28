#pragma once
#include "shell_commands.h"

namespace filter_args {
enum class Kind { Other, Cat, Grep, Wc, Head, Tail };
inline Kind kind(const char* command) {
  if (shell_equal(command,"cat")) return Kind::Cat;
  if (shell_equal(command,"grep")) return Kind::Grep;
  if (shell_equal(command,"wc")) return Kind::Wc;
  if (shell_equal(command,"head")) return Kind::Head;
  if (shell_equal(command,"tail")) return Kind::Tail;
  return Kind::Other;
}
inline bool stdinOperand(const char* arg) { return shell_equal(arg,"-"); }
struct Inputs {
  Kind command;
  const char* pattern;
  u32 first, end;
  bool hasFiles() const { return files; }
  bool files;
  u32 lines=10;
};
inline bool lineCount(const char* text,u32& value) {
  if (!*text) return false;
  value=0;
  for (;*text;++text) {
    const u32 digit=*text-'0';
    if (digit>9 || value>(~0u-digit)/10) return false;
    value=value*10+digit;
  }
  return true;
}
// Both the grant decision and the worker use the same operand boundaries.
inline bool parse(u32 argc, const char* const* argv, Inputs& inputs) {
  if (!argc) return false;
  inputs={kind(argv[0]),nullptr,1,argc,false};
  if (inputs.command==Kind::Other) return false;
  const bool limited=inputs.command==Kind::Head || inputs.command==Kind::Tail;
  if (limited && argc>1 && shell_equal(argv[1],"-n")) {
    if (argc<3 || !lineCount(argv[2],inputs.lines)) return false;
    inputs.first=3;
  }
  if (inputs.first<argc && argv[inputs.first][0]=='-' && argv[inputs.first][1]) {
    if (!shell_equal(argv[inputs.first],"--")) return false;
    ++inputs.first;
  }
  if (limited && argc-inputs.first>1) return false;
  if (inputs.command==Kind::Grep) {
    if (inputs.first==argc) return false;
    inputs.pattern=argv[inputs.first++];
  }
  for (u32 i=inputs.first;i<argc;++i)
    if (!stdinOperand(argv[i])) inputs.files=true;
  return true;
}
}
