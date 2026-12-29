#ifndef PAVONIS_DISK_LIMITS_H
#define PAVONIS_DISK_LIMITS_H
#include "types.h"

namespace ata {
constexpr u32 SectorBytes = 512;
constexpr u32 Lba28Sectors = 0x10000000u;
constexpr u64 Lba48Sectors = 1ull << 48;
enum class Address { Invalid, Legacy, Extended };
inline Address address(u64 capacity, bool extended, u64 first, u32 count) {
  if (!count || count > 65536 / SectorBytes || first >= capacity || count > capacity - first)
    return Address::Invalid;
  if (first <= Lba28Sectors - count) return Address::Legacy;
  return extended && first <= Lba48Sectors - count ? Address::Extended : Address::Invalid;
}
// Word 47 advertises capability. Word 59 describes a previous setting,
// which we never rely on: only a successful SET MULTIPLE enables grouping.
inline u8 read_group(const u16* words) {
  const u32 limit = words[47] & 0xff;
  if ((words[47] >> 8) != 0x80 || limit < 2 || limit > 128 || (limit & (limit - 1))) return 0;
  return limit > 16 ? 16 : (u8)limit;
}
inline u8 read_command(bool extended, u8 group) {
  return group ? (extended ? 0x29 : 0xc4) : (extended ? 0x24 : 0x20);
}
inline u64 identify(const u16* words, bool& extended, bool& unsupported) {
  unsupported = (words[106] & 0xd000) == 0x5000 && (words[117] != 256 || words[118]);
  extended = (words[83] & 0xc400) == 0x4400;
  if (unsupported) return 0;
  if (extended) {
    u64 size = 0;
    for (int i = 103; i >= 100; --i) size = (size << 16) | words[i];
    return size <= Lba48Sectors ? size : 0;
  }
  u32 size = words[60] | ((u32)words[61] << 16);
  return size <= Lba28Sectors ? size : 0;
}
}
#endif
