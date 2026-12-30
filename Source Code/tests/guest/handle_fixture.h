#ifndef PAVONIS_TEST_HANDLE_FIXTURE_H
#define PAVONIS_TEST_HANDLE_FIXTURE_H

#include "../../user/platform/include/sdk.h"

namespace handle_fixture {

// Storage bound follows the low-byte encoding. Never probe beyond the
// capacity reported by this running kernel.
constexpr u32 SlotMask = 0xffu;
inline u32 capacity() {
  SystemInfo info{};
  if (QuerySystemInfo(&info) != S_OK || info.max_handles < 3 || info.max_handles > SlotMask) {
    Log("USER PROBE FAIL: invalid handle capacity\n");
    Exit(1);
  }
  return info.max_handles;
}

inline int duplicateIntoClosedSlot(int source, u32 rights, u32 closed) {
  const u32 limit = capacity();
  int copies[SlotMask];
  unsigned count = 0;
  int result = S_LIMIT;
  // Keep other slots occupied until the allocator selects the closed slot.
  while (count < limit) {
    const int handle = api(SYS_DUP, (u32)source, rights, 0);
    if (handle < 0 || ((u32)handle & SlotMask) == (closed & SlotMask)) {
      result = handle;
      break;
    }
    copies[count++] = handle;
  }
  while (count) {
    const int status = Close(copies[--count]);
    if (status != S_OK) { result = status; }
  }
  return result;
}

}

#endif
