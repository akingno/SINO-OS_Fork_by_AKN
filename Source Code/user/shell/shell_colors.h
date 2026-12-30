#pragma once
#include "../platform/include/config.h"

namespace pavonis::colors {
constexpr const char* names[]={
  "black","blue","green","cyan","red","magenta","brown","lightgray",
  "darkgray","lightblue","lightgreen","lightcyan","lightred","lightmagenta","yellow","white"
};
enum Role { Text,Background,Prompt,Path,Command,Argument,Option,String,Variable,Operator,Error,Warning,Success,Count };
constexpr const char* keys[Count]={
  "text","background","prompt","path","command","argument","option","string",
  "variable","operator","error","warning","success"
};
struct Palette {
  u8 index[Count]={7,0,10,11,10,7,11,14,13,15,12,14,10};
};
inline config::Result load(const char* data,u32 size,Palette& active) {
  Palette candidate;
  bool seen[Count]{};
  auto result=config::parse(data,size,[&](config::Field key,config::Field value,u32)->const char* {
    u32 role=0,color=0;
    while (role<Count && !key.equals(keys[role])) { ++role; }
    if (role==Count) { return "unknown key"; }
    if (seen[role]) { return "duplicate key"; }
    while (color<16 && !value.equals(names[color])) { ++color; }
    if (color==16) { return "unknown color"; }
    if (role==Background && color>=8) { return "background must be 0-7"; }
    seen[role]=true;
    candidate.index[role]=(u8)color;
    return nullptr;
  });
  if (!result.error) { active=candidate; }
  return result;
}
}
