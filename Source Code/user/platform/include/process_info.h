#ifndef PAVONIS_USER_PROCESS_INFO_H
#define PAVONIS_USER_PROCESS_INFO_H
#include "sdk.h"
static inline void process_number(u64 value, char* out) {
  char reverse[21]; u32 count = 0;
  do {
    u64 quotient = 0; u32 remainder = 0;
    for (u32 bit = 64; bit; --bit) {
      remainder = (remainder << 1) | (u32)((value >> (bit - 1)) & 1);
      if (remainder >= 10) { remainder -= 10; quotient |= 1ull << (bit - 1); }
    }
    reverse[count++] = (char)('0' + remainder); value = quotient;
  } while (value);
  for (u32 i = 0; i < count; ++i) { out[i] = reverse[count - i - 1]; }
  out[count] = 0;
}
#endif
