#pragma once
#include "../../src32/types.h"
inline int shell_integer(const char *text, i32 *out) {
  u32 value = 0, limit = 2147483647u;
  int negative = *text == '-';
  if (negative) {
    text++;
    limit++;
  }
  if (!*text) { return -1; }
  for (; *text; text++) {
    if (*text < '0' || *text > '9') { return -1; }
    u32 digit = (u32)(*text - '0');
    if (value > (limit - digit) / 10) { return -1; }
    value = value * 10 + digit;
  }
  *out = (i32)(negative ? 0u - value : value);
  return 0;
}
