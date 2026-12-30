#pragma once
#include "shell_commands.h"

namespace filter_args {
enum class Kind { Other, Cat, Grep, Wc, Head, Tail, Stat, Uniq, Sort, Tee };
inline Kind kind(const char* command) {
  if (shell_equal(command,"cat")) return Kind::Cat;
  if (shell_equal(command,"grep")) return Kind::Grep;
  if (shell_equal(command,"wc")) return Kind::Wc;
  if (shell_equal(command,"head")) return Kind::Head;
  if (shell_equal(command,"tail")) return Kind::Tail;
  if (shell_equal(command,"stat")) return Kind::Stat;
  if (shell_equal(command,"uniq")) return Kind::Uniq;
  if (shell_equal(command,"sort")) return Kind::Sort;
  if (shell_equal(command,"tee")) return Kind::Tee;
  return Kind::Other;
}
inline bool stdinOperand(const char* arg) { return shell_equal(arg,"-"); }
enum Column : u32 { Lines=1, Words=2, Bytes=4 };
struct Inputs {
  Kind command;
  const char* pattern;
  u32 first, end;
  bool hasFiles() const { return files; }
  bool files;
  u32 lines=10;
  bool number=false, ignoreCase=false, invert=false, count=false, reverse=false, append=false, recursive=false;
  u32 columns=0;
  bool multiple() const { return recursive || end-first>1; }
};
inline bool option(Inputs& inputs,char c) {
  if (inputs.command==Kind::Grep && c=='r') { inputs.recursive=true; return true; }
  if (inputs.command==Kind::Tee && c=='a') { inputs.append=true; return true; }
  if (inputs.command==Kind::Uniq && c=='c') { inputs.count=true; return true; }
  if (inputs.command==Kind::Sort && c=='r') { inputs.reverse=true; return true; }
  if (inputs.command==Kind::Wc) {
    if (c=='l') inputs.columns|=Lines;
    else if (c=='w') inputs.columns|=Words;
    else if (c=='c') inputs.columns|=Bytes;
    else return false;
    return true;
  }
  if (inputs.command!=Kind::Grep && inputs.command!=Kind::Cat) return false;
  if (c=='n') inputs.number=true;
  else if (inputs.command!=Kind::Grep) return false;
  else if (c=='i') inputs.ignoreCase=true;
  else if (c=='v') inputs.invert=true;
  else if (c=='c') inputs.count=true;
  else return false;
  return true;
}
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
  while (inputs.first<argc && argv[inputs.first][0]=='-' && argv[inputs.first][1]) {
    const char* arg=argv[inputs.first++];
    if (shell_equal(arg,"--")) break;
    for (++arg;*arg;++arg) if (!option(inputs,*arg)) return false;
  }
  if (inputs.command==Kind::Wc && !inputs.columns) inputs.columns=Lines|Words|Bytes;
  if ((limited || inputs.command==Kind::Uniq || inputs.command==Kind::Sort) &&
      argc-inputs.first>1) return false;
  if (inputs.command==Kind::Grep) {
    if (inputs.first==argc) return false;
    inputs.pattern=argv[inputs.first++];
  }
  if (inputs.command==Kind::Tee && argc-inputs.first!=1) return false;
  if (inputs.command==Kind::Stat && inputs.first==argc) return false;
  for (u32 i=inputs.first;i<argc;++i) {
    if (!stdinOperand(argv[i])) inputs.files=true;
    else if (inputs.command==Kind::Stat || inputs.command==Kind::Tee) return false;
  }
  return true;
}
}
