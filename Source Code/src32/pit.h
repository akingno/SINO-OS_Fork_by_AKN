#pragma once
#include "types.h"

namespace pit {
constexpr u32 Hz=100;

// IRQ0 is the sole writer. Existing deadlines keep using the low word.
inline void advance(volatile u32& low,volatile u32& high) {
  if (++low==0) ++high;
}
inline u64 combine(u32 low,u32 high) {
  return ((u64)high<<32)|low;
}
}
