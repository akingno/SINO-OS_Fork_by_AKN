#pragma once
#include "../types.h"

// Pavonis static ELF32 loader contract. Only the supplied prefix is readable.
namespace xqtb {
struct Segment {
  u32 offset, address, fileBytes, memoryBytes;
};
struct Image {
  u32 entry, abi;
  Segment code, data;
};
constexpr u32 Page = 4096, Base = 0x40000000, End = 0x80000000;
constexpr u32 MinAbi = 1, CurrentAbi = 1;

namespace detail {
inline u32 word(const u8* p) {
  return p[0] | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}
inline u32 half(const u8* p) { return p[0] | (u32(p[1]) << 8); }
inline u64 align(u32 n, u32 a) { return (u64(n) + a - 1) & ~(u64(a) - 1); }

inline bool notes(const u8* p, u32 size, u32& abi) {
  if (!size) return false;
  while (size) {
    if (size < 12) return false;
    const u32 names = word(p), bytes = word(p+4), type = word(p+8);
    const u64 length = 12 + align(names,4) + align(bytes,4);
    if (length > size || (names && p[12+names-1])) return false;
    if (names == 8 && type == 1) {
      constexpr char owner[] = "Pavonis";
      bool match = true;
      for (u32 i=0; i<8; ++i) if (p[12+i] != owner[i]) match = false;
      if (match) {
        if (abi || bytes != 4) return false;
        abi = word(p+20);
        if (abi < MinAbi || abi > CurrentAbi) return false;
      }
    }
    p += length;
    size -= length;
  }
  return true;
}
}

inline bool validate(const u8* page, u32 available, u64 fileSize, Image& out) {
  using namespace detail;
  out = {};
  if (!page || available < 52 || available > Page || available > fileSize ||
      word(page) != 0x464c457f || word(page+4) != 0x00010101 || page[8] ||
      half(page+16) != 2 || half(page+18) != 3 || word(page+20) != 1 ||
      word(page+36) || half(page+40) != 52 || half(page+42) != 32) return false;
  const u32 table = word(page+28), count = half(page+44);
  if (table < 52 || table%4 || count < 2 || count > 16 ||
      u64(table) + count*32 > available) return false;
  Image result{};
  result.entry = word(page+24);
  u32 loads = 0;
  for (u32 i=0; i<count; ++i) {
    const u8* h = page + table + i*32;
    const u32 type = word(h), flags = word(h+24), alignment = word(h+28);
    const Segment seg{word(h+4),word(h+8),word(h+16),word(h+20)};
    if (type == 4) {
      if (seg.offset < table + count*32 || seg.offset%4 || alignment != 4 ||
          u64(seg.offset)+seg.fileBytes > available ||
          !notes(page+seg.offset, seg.fileBytes, result.abi)) return false;
      continue;
    }
    if (type != 1 || ++loads > 2 || alignment != Page || seg.offset%Page ||
        seg.offset < Page || seg.address%Page || seg.address < Base ||
        !seg.memoryBytes || seg.fileBytes > seg.memoryBytes ||
        u64(seg.offset)+seg.fileBytes > fileSize ||
        seg.address + align(seg.memoryBytes,Page) > End) return false;
    if (loads == 1) {
      if (flags != 5 || seg.address != Base || seg.fileBytes != seg.memoryBytes ||
          result.entry < Base || result.entry-Base >= seg.fileBytes) return false;
      result.code = seg;
    } else {
      if (flags != 6 || seg.address < Base + align(result.code.memoryBytes,Page) ||
          seg.offset < u64(result.code.offset)+result.code.fileBytes) return false;
      result.data = seg;
    }
  }
  if (!loads || !result.abi) return false;
  out = result;
  return true;
}
}
