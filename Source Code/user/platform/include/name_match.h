#pragma once
#include "../../../src32/types.h"

namespace pavonis::names {
// One Unicode scalar, or one byte for malformed input. Never read past NUL.
inline u32 step(const char* s) {
  const u8 a=s[0];
  if (a<0xc2 || a>0xf4) { return 1; }
  const u32 n=a<0xe0 ? 2 : a<0xf0 ? 3 : 4;
  for (u32 i=1;i<n;++i) {
    if (((u8)s[i]&0xc0)!=0x80) { return 1; }
  }
  const u8 b=s[1];
  if ((a==0xe0 && b<0xa0) || (a==0xed && b>=0xa0) ||
      (a==0xf0 && b<0x90) || (a==0xf4 && b>=0x90)) { return 1; }
  return n;
}
// Null mask is for find -name. Shell marks only direct, unquoted operators.
inline bool match(const char* pattern,u32 size,const char* name,const u8* mask=nullptr) {
  u32 i=0, resume=0;
  const char* retry=nullptr;
  while (*name) {
    if (*name=='/') { return false; }
    const bool active=i<size && (!mask || mask[i]);
    if (active && pattern[i]=='*') { resume=++i; retry=name; continue; }
    if (active && pattern[i]=='?') { ++i; name+=step(name); continue; }
    if (i<size && pattern[i]==*name) { ++i; ++name; continue; }
    if (!retry || !*retry) { return false; }
    retry+=step(retry);
    name=retry;
    i=resume;
  }
  while (i<size && pattern[i]=='*' && (!mask || mask[i])) { ++i; }
  return i==size;
}
inline int compare(const char* a,const char* b) {
  while (*a && *a==*b) { ++a; ++b; }
  return (int)(u8)*a-(int)(u8)*b;
}
}
