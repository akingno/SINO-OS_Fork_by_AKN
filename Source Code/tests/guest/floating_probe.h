#pragma once
#include "../../user/platform/include/sdk.h"

namespace floating {
static int defaults(void*) {
  unsigned short cw;
  int value;
  // (2^53 + 1) - 2^53 is zero at 53 bits and one at 64 bits.
  const double large = 9007199254740992.;
  asm volatile("fnstcw %0; fldl %2; fld1; faddp; fsubl %2; fistpl %1"
               : "=m"(cw), "=m"(value) : "m"(large) : "st","st(1)");
  return cw != 0x27f || value;
}
static int compute(void* seed) {
  int n = (int)seed;
  u32 base = AnonMap(4096*16);
  if (AnonMapStatus(base)) return 1;
  for (int i=0;i<8;++i) {
    int v=n+i;
    asm volatile("fildl %0" :: "m"(v));
  }
  for (int i=0;i<16;++i) {
    *(volatile int*)(base+4096*i)=n;
    asm volatile("fadd %%st(0),%%st(0); fincstp" ::: "memory");
    Yield(1);
  }
  if (AnonUnmap((void*)base)) return 2;
  for (int i=7;i>=0;--i) {
    int v;
    asm volatile("fistpl %0" : "=m"(v));
    if (v!=4*(n+i)) return 3;
  }
  return 0;
}
static bool joined(int tid) {
  ThreadResult r{};
  return tid>0 && !pavonis::thread::join(tid,&r,500) && !r.code;
}
static int run(const char* mode) {
  if (streq(mode,"clean")) {
    unsigned char state[108];
    asm volatile("fnsave %0" : "=m"(state));
    for (int i=28;i<108;++i) if (state[i]) return 1;
  } else if (streq(mode,"dirty")) {
    for(int i=0;i<8;++i) asm volatile("fldpi");
  } else if (streq(mode,"defaults")) {
    unsigned short cw=0x077f;
    asm volatile("fldcw %0" :: "m"(cw));
    if (!joined(pavonis::thread::create(defaults))) return 2;
    unsigned short after;
    asm volatile("fnstcw %0" : "=m"(after));
    if (after!=cw) return 3;
  } else if (streq(mode,"divide")) {
    volatile double one=1, zero=0;
    union { double d; u64 bits; } inf{one/zero};
    if (inf.bits!=0x7ff0000000000000ULL) return 4;
    Log("FP infinity\n");
    unsigned short cw=0x027b;
    asm volatile("fnclex; fldcw %0; fld1; fdivl %1; fwait" :: "m"(cw),"m"(zero));
    return 5;
  } else if (streq(mode,"victim")) {
    asm volatile("fldpi");
    Log("FP victim ready\n");
    for (;;) { asm volatile("fchs"); Yield(1); }
  } else {
    int n=streq(mode,"other")?73:11;
    int tid=pavonis::thread::create(compute,(void*)(n+16));
    if (compute((void*)n) || !joined(tid)) return 6;
  }
  Log("FP PASS "); Log(mode); Log("\n");
  return 0;
}
}
