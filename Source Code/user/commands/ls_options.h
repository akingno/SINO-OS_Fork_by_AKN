#pragma once
#include "../../src32/types.h"

namespace listing {
struct Options {
  u32 path=1;
  bool all=false, longForm=false, human=false, size=false, reverse=false, recursive=false;
};

inline bool parse(u32 argc,const char* const* argv,Options& opts,u32 first=1) {
  opts={};
  opts.path=first;
  while (opts.path<argc && argv[opts.path][0]=='-') {
    const char* p=argv[opts.path++]+1;
    if (*p=='-' && !p[1]) break;
    if (!*p) return false;
    for (;*p;++p) {
      switch (*p) {
        case 'R': opts.recursive=true; break;
        case 'a': opts.all=true; break;
        case 'l': opts.longForm=true; break;
        case 'h': opts.human=true; break;
        case 'S': opts.size=true; break;
        case 'r': opts.reverse=true; break;
        default: return false;
      }
    }
  }
  return (!opts.human || opts.longForm) && (!opts.reverse || opts.size);
}

// Round the fractional part only. At the largest unit (2^60), ten
// times the remainder plus half a unit still fits in u64.
struct Size { u32 whole, tenth, unit; };
inline Size scaled(u64 bytes) {
  u32 shift=0;
  while (shift<60 && (bytes>>shift)>=1024) shift+=10;
  u32 whole=(u32)(bytes>>shift), tenth=0;
  if (shift) {
    u64 unit=1ull<<shift;
    tenth=(u32)(((bytes&(unit-1))*10+unit/2)>>shift);
    if (tenth==10) { ++whole; tenth=0; }
    if (whole==1024) { whole=1; shift+=10; }
  }
  return {whole,tenth,shift/10};
}
}
