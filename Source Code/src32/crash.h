#pragma once
#include "kernel.h"
#include "klog.h"

namespace crash {
inline const char* kind(u32 vector) {
  switch (vector) {
    case 0: return "divide error";
    case 3: return "breakpoint";
    case 6: return "illegal instruction";
    case 13: return "general protection";
    case 14: return "bad memory access";
    case 16: return "floating point error";
    default: return "CPU exception";
  }
}
inline void field(const char* name,u32 value) {
  pr_debug(name);
  pr_debug_hex(value);
}
inline void registers(const Frame& f,u32 sp,u32 address) {
  field(" vector=",f.vector); field(" eip=",f.eip); field(" error=",f.error);
  if (f.vector==14) {
    field(" address=",address);
    // Non-PAE page faults need not supply the instruction-fetch bit.
    pr_debug((f.error&2)?" write":((f.error&16)||address==f.eip)?" execute":" read");
  }
  pr_debug("\n");
  field(" eax=",f.eax); field(" ebx=",f.ebx); field(" ecx=",f.ecx); field(" edx=",f.edx);
  field(" esi=",f.esi); field(" edi=",f.edi); field(" esp=",sp); field(" ebp=",f.ebp);
  field(" cs=",f.cs); field(" flags=",f.eflags); pr_debug("\n");
}
struct Trace {
  u32 pc[16];
  unsigned count;
  template<class Present>
  void collect(const Frame& f,u32 bottom,u32 top,u32 start,u32 end,Present present) {
    pc[0]=f.eip;
    count=1;
    u32 bp=f.ebp;
    while (count<16 && top>=8 && bp>=bottom && bp<=top-8 && !(bp&3)) {
      if (!present(bp) || !present(bp+4)) break;
      const volatile u32* words=(const volatile u32*)bp;
      u32 next=words[0], ret=words[1];
      if (ret<start || ret>=end) break;
      pc[count++]=ret;
      if (next<=bp) break;
      bp=next;
    }
  }
  void print() const {
    pr_debug(" trace:");
    for (unsigned i=0;i<count;++i) field(" ",pc[i]);
    pr_debug("\n");
  }
};
}
