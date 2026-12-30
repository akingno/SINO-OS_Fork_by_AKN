#pragma once
#include "../../../src32/api.h"
#include "../../../src32/calendar_day.h"

namespace clock_text {
inline void pair(char* out,u32 value) {
  out[0]=(char)('0'+value/10);
  out[1]=(char)('0'+value%10);
}

// Take one coherent sample. Leave the output untouched on every error.
template<class Read>
int dateLine(Read read,char (&out)[21]) {
  CalendarTime value{};
  int rc=read(&value);
  if (rc!=S_OK) return rc;
  if (value.size!=sizeof(value) || value.version!=1 ||
      !calendar_day_valid(value.year,value.month,value.day) ||
      value.hour>23 || value.minute>59 || value.second>59) return S_CORRUPT;
  pair(out,value.year/100);
  pair(out+2,value.year%100);
  out[4]=out[7]='-';
  pair(out+5,value.month);
  pair(out+8,value.day);
  out[10]=' ';
  pair(out+11,value.hour);
  out[13]=out[16]=':';
  pair(out+14,value.minute);
  pair(out+17,value.second);
  out[19]='\n';
  out[20]=0;
  return S_OK;
}

struct Elapsed {
  u64 days;
  u32 hours, minutes, seconds;
};

// Freestanding i386 has no compiler runtime for 64-bit division.
inline u64 divide(u64 n,u32 divisor,u32& remainder) {
  u64 q=0,r=0;
  for (u32 i=64;i;--i) {
    r=(r<<1)|((n>>(i-1))&1);
    if (r>=divisor) { r-=divisor; q|=1ull<<(i-1); }
  }
  remainder=(u32)r;
  return q;
}

inline bool elapsed(u64 ticks,u32 hz,Elapsed& out) {
  if (!hz) return false;
  u32 fraction,within;
  u64 seconds=divide(ticks,hz,fraction);
  u64 days=divide(seconds,86400,within);
  out={days,within/3600,within/60%60,within%60};
  return true;
}
}
