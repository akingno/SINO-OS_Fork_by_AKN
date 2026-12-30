#pragma once
#include "shell_commands.h"

namespace finding {
struct Options {
  const char* path=".";
  const char* pattern=nullptr;
  char type=0;
  u32 depth=~0u;
};
inline bool parse(u32 argc,const char* const* argv,Options& out,u32 i=1) {
  out={};
  if (i<argc && shell_equal(argv[i],"--")) {
    if (++i==argc) { return false; }
    out.path=argv[i++];
  } else if (i<argc && argv[i][0]!='-') { out.path=argv[i++]; }
  bool bounded=false;
  while (i<argc) {
    const char* key=argv[i++];
    if (i==argc) { return false; }
    const char* value=argv[i++];
    if (!out.pattern && shell_equal(key,"-name")) { out.pattern=value; }
    else if (!out.type && shell_equal(key,"-type") && (*value=='d' || *value=='f') && !value[1]) {
      out.type=*value;
    } else if (!bounded && shell_equal(key,"-maxdepth") && *value) {
      bounded=true;
      out.depth=0;
      for (;*value;++value) {
        const u32 digit=*value-'0';
        if (digit>9 || out.depth>(~0u-digit)/10) { return false; }
        out.depth=10*out.depth+digit;
      }
    } else { return false; }
  }
  return *out.path;
}
}
