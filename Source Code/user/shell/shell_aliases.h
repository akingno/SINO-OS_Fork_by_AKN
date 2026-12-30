#pragma once
#include "../platform/include/config.h"
#include "pvsh_parse.h"
#include "../commands/shell_commands.h"

namespace pavonis::aliases {
struct Entry {
  const char* key;
  const char* value;
  const char* command;
  const Entry* next=nullptr;
  u32 row=0, fixed=0, bytes=0;
  const char* arguments=nullptr;
  u32 localBytes=0;
};
constexpr Entry defaults[]={
  {"DIR","ls","ls"},{"dir","ls","ls"},{"TYPE","cat","cat"},{"type","cat","cat"},
  {"LS","ls","ls"},{"CAT","cat","cat"},{"cls","clear","clear"},{"md","mkdir","mkdir"},
  {"del","rm","rm"},{"copy","cp","cp"},{"ren","mv","mv"}
};
inline u32 length(const char* s) {
  u32 n=0;
  while (s[n]) { ++n; }
  return n;
}
struct Table {
  Entry* entries=nullptr;
  u32 count=0;
  const Entry* find(config::Field name) const {
    for (u32 i=0;i<count;++i) {
      if (name.equals(entries[i].key)) { return entries+i; }
    }
    for (const auto& e:defaults) {
      if (name.equals(e.key)) { return &e; }
    }
    return nullptr;
  }
  const Entry* find(const char* name) const { return find({name,length(name)}); }
  template<class Emit> void each(Emit emit) const {
    for (const auto& e:defaults) {
      if (find(e.key)==&e) { emit(e); }
    }
    for (u32 i=0;i<count;++i) { emit(entries[i]); }
  }

  // Compare the original token, never the decoded result of quotes, escapes
  // or environment expansion. Redirect operands have their own arena.
  int expand(const char* line,const ShellPlan& plan,const ShellStage& stage,
             ShellWords& words,u32 capacity,u8* mask=nullptr) const {
    if (!words.argc) { return 0; }
    u32 token=stage.first;
    while (token<stage.end && plan.tokens[token].op!=ShellOp::Word) {
      token+=plan.tokens[token].op==ShellOp::Merge ? 1 : 2;
    }
    if (token==stage.end) { return 0; }
    const auto& t=plan.tokens[token];
    const Entry* entry=find({line+t.begin,(u32)(t.end-t.begin)});
    if (!entry) { return 0; }
    const u32 old=length(entry->key)+1, command=length(entry->command)+1;
    const u32 prefix=command+entry->bytes, total=prefix+words.used-old;
    if (words.argc+entry->fixed>SHELL_WORDS ||
        total+4*(words.argc+entry->fixed+2)>capacity) { return -2; }
    char* dst=words.bytes;
    if (prefix>old) {
      for (u32 i=words.used;i>old;--i) { dst[prefix+i-old-1]=dst[i-1]; if (mask) { mask[prefix+i-old-1]=mask[i-1]; } }
    } else if (prefix<old) {
      for (u32 i=old;i<words.used;++i) { dst[prefix+i-old]=dst[i]; if (mask) { mask[prefix+i-old]=mask[i]; } }
    }
    for (u32 i=words.argc;i>1;--i) {
      words.offsets[i-1+entry->fixed]=prefix+words.offsets[i-1]-old;
    }
    if (mask) { for (u32 i=0;i<prefix;++i) { mask[i]=0; } }
    for (u32 i=0;i<command;++i) { dst[i]=entry->command[i]; }
    // Outer aliases supply the last fixed words. Fill from the end.
    u32 pos=prefix;
    for (auto e=entry;e && e->fixed;e=e->next) {
      pos-=e->localBytes;
      for (u32 j=0;j<e->localBytes;++j) { dst[pos+j]=e->arguments[j]; }
    }
    u32 index=1;
    for (u32 i=command;i<prefix;++i) {
      if (!dst[i-1]) { words.offsets[index++]=i; }
    }
    words.argc+=entry->fixed;
    words.used=total;
    return 0;
  }
};
inline Table active{};
}
