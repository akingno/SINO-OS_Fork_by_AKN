#pragma once
#include "../../../src32/types.h"

namespace pavonis::cpu {
// The scheduler requires CPUID before entering user mode. Extended brand
// leaves are optional. Never send untrusted firmware/hypervisor bytes as CSI.
struct Name {
  char text[49]{};
  bool brand=false;
  void assign(const char* raw,u32 length) {
    u32 n=0;
    bool space=false;
    for (u32 i=0;i<length && raw[i] && n<48;++i) {
      const u8 c=raw[i];
      if (c<=32 || c>126) { space=n!=0; continue; }
      if (space) {
        if (n+1>=48) { break; }
        text[n++]=' ';
        space=false;
      }
      text[n++]=(char)c;
    }
    text[n]=0;
  }
};
struct Leaf { u32 a,b,c,d; };
inline Leaf query(u32 id) {
  Leaf x{};
  __asm__ volatile("cpuid" : "=a"(x.a),"=b"(x.b),"=c"(x.c),"=d"(x.d) : "a"(id),"c"(0));
  return x;
}
inline Name read() {
  Name name{};
  const u32 last=query(0x80000000u).a;
  if (last>=0x80000004u) {
    Leaf data[3];
    for (u32 i=0;i<3;++i) { data[i]=query(0x80000002u+i); }
    name.assign((const char*)data,sizeof(data));
    name.brand=name.text[0]!=0;
  }
  if (!name.brand) {
    const Leaf basic=query(0);
    const u32 vendor[]={basic.b,basic.d,basic.c};
    name.assign((const char*)vendor,sizeof(vendor));
  }
  return name;
}
}
