#ifndef PAVONIS_SHELL_COMPLETION_H
#define PAVONIS_SHELL_COMPLETION_H
#include "fs_client.h"
#include "pvsh_parse.h"
namespace pavonis::shell_completion {
struct Word { u32 begin=0,end=0; bool command=true, mkdirOption=false; char prefix[FILE_V2_PATH_BYTES]{}; };
// Decode only the prefix before the caret, but replace the complete raw word.
// Quotes may be unfinished at the caret. Never normalize filesystem components.
inline int locate(const char* line,u32 length,u32 cursor,Word& out) {
  if(!line || cursor>length || length>=SHELL_LINE) return S_INVALID;
  bool command=true,target=false,mkdirOption=false;
  u32 at=0;
  for(;;) {
    out.command=command && !target;
    out.mkdirOption=mkdirOption && !target;
    if(at==length || shell_space(line[at])) {
      if(at==cursor) { out.begin=out.end=at; out.prefix[0]=0; return S_OK; }
      ++at;
      continue;
    }
    ShellToken t;
    if(!shell_lex(line,length,at,t,true)) return S_INVALID;
    if(t.op==ShellOp::Word) {
      if(cursor<=at) {
        out.begin=t.begin; out.end=t.end;
        ShellExpansion prefix{out.prefix,sizeof(out.prefix),0,nullptr,0};
        u32 pos=t.begin;
        return shell_word(line,at,pos,&prefix,true,cursor) ? S_INVALID : S_OK;
      }
      if(!target) {
        // Only the first argument of a literal mkdir or its md alias.
        auto matches=[&](const char* text) {
          u32 i=t.begin;
          while (i<t.end && *text && line[i]==*text) { ++i; ++text; }
          return i==t.end && !*text;
        };
        mkdirOption=command && (matches("mkdir") || matches("md"));
        command=false;
      }
      target=false;
    } else {
      if(cursor<at) return S_INVALID;
      if(t.op>=ShellOp::Pipe) { command=true; mkdirOption=false; }
      target=t.op<ShellOp::Merge;
    }
  }
}
}
#endif
