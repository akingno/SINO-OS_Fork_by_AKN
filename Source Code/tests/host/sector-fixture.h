#pragma once
#include "../../src32/fs/block_device.h"

namespace fs::block {
// Preserve per-sector failure injection and write traces for host fixtures.
template<auto Read, auto Write, auto Flush>
DeviceOps test_ops() {
  return {
    [](void* p, u64 first, u32 count, u8* data) -> IoResult {
      for (u32 i = 0; i < count; ++i) {
        Status s = Read(p, first + i, data + i * 512);
        if (s != Status::Ok) return {s, i * 512};
      }
      return {Status::Ok, count * 512};
    },
    [](void* p, u64 first, u32 count, const u8* data) -> IoResult {
      for (u32 i = 0; i < count; ++i) {
        Status s = Write(p, first + i, data + i * 512);
        if (s != Status::Ok) return {s, i * 512};
      }
      return {Status::Ok, count * 512};
    }, Flush};
}
}
