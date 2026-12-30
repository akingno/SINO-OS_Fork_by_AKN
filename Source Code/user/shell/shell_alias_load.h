#pragma once
#include "shell_aliases.h"

namespace pavonis::aliases {
inline void reset() {
  free(active.entries);
  active={};
}
inline config::Result resolve(Table& table,char* cursor) {
  for (u32 i=0;i<table.count;++i) {
    auto& e=table.entries[i];
    u32 n=0;
    while (e.value[n] && !shell_space(e.value[n])) { ++n; }
    const config::Field target{e.value,n};
    e.next=table.find(target);
    if (!e.next) {
      for (const auto& item:shell_commands) {
        if (target.equals(item.name)) { e.command=item.name; break; }
      }
      if (!e.command) { return {e.row,"unknown alias target"}; }
    }
    e.arguments=cursor;
    while (e.value[n]) {
      while (shell_space(e.value[n])) { ++n; }
      ++e.fixed;
      while (e.value[n] && !shell_space(e.value[n])) { *cursor++=e.value[n++]; }
      *cursor++=0;
    }
    e.localBytes=e.bytes=(u32)(cursor-e.arguments);
  }
  // Bound walks by the actual graph size. Keep shared suffixes in the
  // original allocation instead of duplicating potentially long argv lists.
  for (u32 i=0;i<table.count;++i) {
    auto& e=table.entries[i];
    const Entry* p=&e;
    u32 hops=0,fixed=e.fixed,bytes=e.bytes;
    while (!p->command) {
      if (++hops>table.count) { return {p->row,"alias cycle"}; }
      p=p->next;
      fixed+=p->fixed;
      bytes+=p->bytes;
    }
    e.fixed=fixed;
    e.bytes=bytes;
    e.command=p->command;
    if (e.fixed>=SHELL_WORDS || length(e.command)+1+e.bytes>SHELL_LINE) {
      return {e.row,"alias expansion too long"};
    }
  }
  return {};
}
inline config::Result load(const char* data,u32 size) {
  u32 count=0,bytes=0;
  auto result=config::parse(data,size,[&](config::Field k,config::Field v,u32)->const char* {
    ++count;
    bytes+=k.size+2*v.size+2;
    return nullptr;
  });
  if (result.error) { return result; }
  if (!count) { reset(); return {}; }
  Table candidate{};
  candidate.entries=(Entry*)malloc(count*sizeof(Entry)+bytes);
  if (!candidate.entries) { return {0,"not enough memory"}; }
  char* cursor=(char*)(candidate.entries+count);
  auto store=[&](config::Field f) {
    char* start=cursor;
    for (u32 i=0;i<f.size;++i) { *cursor++=f.p[i]; }
    *cursor++=0;
    return start;
  };
  result=config::parse(data,size,[&](config::Field k,config::Field v,u32 row)->const char* {
    if (k.size>=SHELL_LINE) { return "alias name too long"; }
    for (u32 i=0;i<k.size;++i) {
      if (!shell_name_char(k.p[i],!i) && !(i && k.p[i]=='-')) { return "invalid alias name"; }
    }
    for (u32 i=0;i<v.size;++i) {
      const char c=v.p[i];
      if (shell_operator(c) || c=='$' || c=='\\' || c=='\'' || c=='"' ||
          ((u8)c<32 && c!='\t') || c==127) { return "expected literal words"; }
    }
    const Entry* previous=candidate.find(k);
    if (previous && previous->row) { return "duplicate key"; }
    const char* key=store(k);
    if (shell_command(key)) { return "command name reserved"; }
    candidate.entries[candidate.count++]={key,store(v),nullptr,nullptr,row};
    return nullptr;
  });
  if (!result.error) { result=resolve(candidate,cursor); }
  if (result.error) { free(candidate.entries); return result; }
  reset();
  active=candidate;
  return {};
}
}
