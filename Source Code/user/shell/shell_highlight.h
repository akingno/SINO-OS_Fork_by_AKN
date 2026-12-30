#pragma once
#include "../../src32/api.h"
#include "pvsh_parse.h"
#include "shell_aliases.h"
#include "shell_colors.h"

namespace pavonis::colors {
// The frame already contains "pvsh:" + path + " $ " and the original input.
inline void highlight(TerminalEdit& frame,u32 prefix,const Palette& colors) {
  frame.runs=0;
  constexpr u32 label=sizeof("pvsh:")-1;
  if (prefix<label+4 || prefix>frame.bytes || frame.bytes-prefix>=SHELL_LINE) { return; }
  auto span=[&](u32 end,Role role) {
    const u8 fg=colors.index[role];
    if (frame.runs && frame.styles[frame.runs-1].foreground==fg) {
      frame.styles[frame.runs-1].end=(u16)end;
    } else if (frame.runs<TERM_EDIT_RUNS) {
      frame.styles[frame.runs++]={(u16)end,fg,colors.index[Background]};
    } else { return false; }
    return true;
  };
  span(label,Prompt);
  span(prefix-3,Path);
  span(prefix,Prompt);
  const u32 size=frame.bytes-prefix;
  const char* raw=frame.text+prefix;
  ShellMark marks[SHELL_LINE]{};
  bool command=true,target=false,options=true;
  for (u32 at=0;at<size;) {
    const u32 start=at;
    Role role=Text;
    ShellToken token{};
    if (shell_space(raw[at])) { ++at; }
    else if (!shell_lex(raw,size,at,token,true,marks)) {
      at=size; // Incomplete spelling. Never retry the same byte or expand it.
    } else if (token.op!=ShellOp::Word) {
      role=Operator;
      target=token.op>=ShellOp::Input && token.op<=ShellOp::ErrorAppend;
      if (token.op>=ShellOp::Pipe) { command=options=true; }
    } else if (target) { target=false; role=Argument; }
    else if (command) {
      command=false;
      char word[SHELL_LINE];
      for (u32 i=start;i<at;++i) { word[i-start]=raw[i]; }
      word[at-start]=0;
      if (shell_command(word) || aliases::active.find(word)) { role=Command; }
    } else {
      role=Argument;
      if (options && raw[start]=='-' && at-start>1) {
        role=Option;
        if (at-start==2 && raw[start+1]=='-') { options=false; }
      }
    }
    for (u32 i=start;i<at;++i) {
      Role actual=marks[i]==ShellMark::Quoted ? String :
                  marks[i]==ShellMark::Variable ? Variable : role;
      if (!span(prefix+i+1,actual)) {
        frame.runs=0;
        span(frame.bytes,Text);
        return;
      }
    }
  }
}
}
