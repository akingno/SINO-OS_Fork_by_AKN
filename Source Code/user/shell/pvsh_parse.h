#ifndef PAVONIS_PVSH_PARSE_H
#define PAVONIS_PVSH_PARSE_H
#include "../../src32/types.h"
#ifdef __cplusplus
extern "C" {
#endif
#define SHELL_LINE 1024u
// Even the shortest two adjacent words require an intervening separator.
#define SHELL_WORDS (SHELL_LINE / 2 + 1)
struct ShellWords {
  u32 argc, used, offsets[SHELL_WORDS];
  char* bytes;
  char literal[SHELL_LINE]; // unexpanded host/editor input
};
static inline bool shell_name_char(char c, bool first) {
  return (c>='a' && c<='z') || (c>='A' && c<='Z') || c=='_' || (!first && c>='0' && c<='9');
}
enum class ShellOp : u8 {
  Word, Input, Output, Append, Error, ErrorAppend, Merge,
  Pipe, And, Or, Sequence, Background, End
};
struct ShellToken { u16 begin,end; ShellOp op; };
struct ShellStage { u16 first,end,argc; }; // token range, excluding separator
struct ShellPipeline { u16 first,count; ShellOp next; };
struct ShellPlan {
  // Each token consumes a byte. Each extra stage requires a separator
  // and at least one byte of its own, even for a redirect-only command.
  ShellToken tokens[SHELL_LINE];
  ShellStage stages[SHELL_WORDS];
  ShellPipeline pipes[SHELL_WORDS];
  u32 count,error;
};
inline bool shell_space(char c) { return c==' ' || c=='\t'; }
inline bool shell_operator(char c) {
  return c=='|' || c=='&' || c==';' || c=='<' || c=='>';
}
struct ShellExpansion {
  char* bytes;
  u32 capacity,used;
  char* (*lookup)(const char*);
  i32 status;
  u8* mask=nullptr;
  bool put(char c,bool active=false) {
    if (used>=capacity) return false;
    if (mask) { mask[used]=active; }
    bytes[used++]=c;
    return true;
  }
  bool number() {
    u32 n=(u32)status;
    if (status<0) { if (!put('-')) return false; n=0u-n; }
    char digits[10]; u32 i=0;
    do { digits[i++]=(char)('0'+n%10); n/=10; } while(n);
    while(i) if (!put(digits[--i])) return false;
    return true;
  }
};
enum class ShellMark : u8 { Plain,Quoted,Variable };
// A null sink checks spelling without consulting the environment. Completion
// decodes a literal prefix and tolerates an open quote at the cursor.
inline int shell_word(const char* s,u32 size,u32& at,ShellExpansion* sink=nullptr,
                      bool editing=false,u32 cursor=SHELL_LINE,ShellMark* marks=nullptr) {
  char quote=0;
  while(at<size) {
    char c=s[at];
    if (!quote && (shell_space(c) || shell_operator(c))) break;
    if ((u8)c<32 && c!='\t') return -1;
    const bool active=!quote && (c=='*' || c=='?');
    u32 source=at++;
    if (marks && quote) { marks[source]=ShellMark::Quoted; }
    if (c=='\\' && quote!='\'') {
      if (at==size || (u8)s[at]<32 || (editing && at==cursor)) return -1;
      if (marks && quote) { marks[at]=ShellMark::Quoted; }
      c=s[at++];
      // Escaping the dollar quotes the entire status spelling, including '?'.
      if (c=='$' && at<size && s[at]=='?') {
        if (sink && source<cursor && !sink->put('$')) return -2;
        source=at;
        c=s[at++];
      }
    } else if (c=='\'' || c=='"') {
      if (!quote) {
        if (marks) { marks[source]=ShellMark::Quoted; }
        quote=c; continue;
      }
      if (quote==c) { quote=0; continue; }
    } else if (c=='$' && quote!='\'') {
      if (sink && !sink->lookup) return -1;
      if (at<size && s[at]=='?') {
        ++at;
        if (sink && !sink->number()) return -2;
      } else {
        bool brace=at<size && s[at]=='{';
        if (brace) ++at;
        u32 start=at;
        while(at<size && shell_name_char(s[at],at==start)) ++at;
        u32 n=at-start;
        if (!n || (brace && (at==size || s[at++]!='}'))) { at=source; return -1; }
        if (sink && sink->lookup) {
          char name[SHELL_LINE];
          for(u32 i=0;i<n;++i) name[i]=s[start+i];
          name[n]=0;
          for(auto* v=sink->lookup(name);v && *v;++v) if (!sink->put(*v)) return -2;
        }
      }
      if (marks) {
        for (u32 i=source;i<at;++i) { marks[i]=ShellMark::Variable; }
      }
      continue;
    } else if (!quote && c=='\x60') {
      at=source; return -1;
    }
    if (sink && source<cursor && !sink->put(c,active)) return -2;
  }
  if (quote && !editing) return -1;
  return sink && !sink->put(0) ? -2 : 0;
}
inline bool shell_lex(const char* s,u32 size,u32& at,ShellToken& t,bool editing=false,ShellMark* marks=nullptr) {
  using Op=ShellOp;
  const u32 begin=at;
  auto finish=[&](Op op) { t={(u16)begin,(u16)at,op}; return true; };
  if(at==size) return finish(Op::End);
  auto take=[&](char c){ if(at==size || s[at]!=c) return false; ++at; return true; };
  if(take('|')) return finish(take('|')?Op::Or:Op::Pipe);
  if(take('&')) return finish(take('&')?Op::And:Op::Background);
  if(take(';')) return finish(Op::Sequence);
  u32 end=at;
  while(end<size && s[end]>='0' && s[end]<='9') ++end;
  if(end<size && (s[end]=='<' || s[end]=='>')) {
    if(end-begin>1) return false;
    bool input=s[end]=='<';
    char fd=end==begin ? (input?'0':'1') : s[begin];
    if(input ? fd!='0' : (fd!='1' && fd!='2')) return false;
    at=end+1;
    if(input) return finish(Op::Input);
    if(take('&')) {
      if(fd!='2' || !take('1') || (at<size && !shell_space(s[at]) && !shell_operator(s[at]))) return false;
      return finish(Op::Merge);
    }
    bool append=take('>');
    return finish(fd=='2' ? (append?Op::ErrorAppend:Op::Error) : (append?Op::Append:Op::Output));
  }
  return !shell_word(s,size,at,nullptr,editing,SHELL_LINE,marks) && finish(Op::Word);
}
inline bool shell_plan(const char* s,u32 size,ShellPlan& p) {
  using Op=ShellOp;
  p.count=p.error=0;
  if(size>=SHELL_LINE) { p.error=SHELL_LINE-1; return false; }
  u32 at=0;
  u16 n=0,stages=0;
  auto spaces=[&](){ while(at<size && shell_space(s[at])) ++at; };
  spaces();
  while(at<size) {
    auto& pipe=p.pipes[p.count++];
    pipe={stages,0,Op::End};
    do {
      ++pipe.count;
      auto& stage=p.stages[stages++];
      stage={n,n,0};
      bool target=false;
      for(;;) {
        auto& t=p.tokens[n++];
        p.error=at;
        if(!shell_lex(s,size,at,t)) { p.error=at; return false; }
        if(target && t.op!=Op::Word) return false;
        if(t.op>=Op::Pipe) {
          if(stage.first==n-1 || (!stage.argc && (pipe.count>1 || t.op==Op::Pipe || t.op==Op::Background))) return false;
          stage.end=n-1;
          pipe.next=t.op;
          break;
        }
        if(t.op==Op::Word && !target) ++stage.argc;
        target=t.op!=Op::Word && t.op!=Op::Merge;
        spaces();
      }
      spaces();
    } while(pipe.next==Op::Pipe);
    if(pipe.next==Op::Background && (p.count!=1 || at!=size)) return false;
    if(at==size && (pipe.next==Op::And || pipe.next==Op::Or)) { p.error=at; return false; }
  }
  return true;
}
// Decode argv and targets separately. The target offsets follow source order.
inline int shell_expand(const char* s,const ShellPlan& p,const ShellStage& stage,
                        ShellWords& args,ShellWords& targets,char* storage,char* paths,u32 capacity,
                        char* (*lookup)(const char*),i32 status,u8* mask=nullptr) {
  args.argc=args.used=targets.argc=targets.used=0;
  args.bytes=storage;
  targets.bytes=paths;
  bool target=false;
  for(u32 i=stage.first;i<stage.end;++i) {
    const auto& t=p.tokens[i];
    if(t.op!=ShellOp::Word) { target=t.op!=ShellOp::Merge; continue; }
    auto& w=target?targets:args;
    ShellExpansion sink{w.bytes,capacity,w.used,lookup,status,mask ? mask+(target?capacity:0) : nullptr};
    u32 at=t.begin;
    int rc=shell_word(s,t.end,at,&sink);
    if(rc) return rc;
    w.offsets[w.argc++]=w.used;
    w.used=sink.used;
    target=false;
  }
  return 0;
}
// Literal argv helper for editor and filesystem round-trip tests.
inline int shell_parse(const char* input,u32 size,ShellWords* w) {
  w->bytes=w->literal;
  w->argc=w->used=0;
  if(size>=SHELL_LINE) return -1;
  ShellExpansion sink{w->bytes,SHELL_LINE,0,nullptr,0};
  for(u32 at=0;at<size;) {
    if(shell_space(input[at])) { ++at; continue; }
    if(shell_operator(input[at])) return -1;
    w->offsets[w->argc++]=sink.used;
    int rc=shell_word(input,size,at,&sink);
    if(rc) return rc;
    w->used=sink.used;
  }
  return 0;
}
inline int shell_integer(const char *text, i32 *out) {
  u32 value = 0, limit = 2147483647u;
  int negative = *text == '-';
  if (negative) {
    text++;
    limit++;
  }
  if (!*text)
    return -1;
  for (; *text; text++) {
    if (*text < '0' || *text > '9')
      return -1;
    u32 digit = (u32)(*text - '0');
    if (value > (limit - digit) / 10)
      return -1;
    value = value * 10 + digit;
  }
  *out = (i32)(negative ? 0u - value : value);
  return 0;
}
#ifdef __cplusplus
}
#endif
#endif
