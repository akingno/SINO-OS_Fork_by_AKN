#ifndef PAVONIS_VFS_CACHED_READ_H
#define PAVONIS_VFS_CACHED_READ_H
#include "backend.h"

namespace vfs {
void invalidate_file(FileIdentity);
IoResult read_cached(const BackendOps&, void*, FileIdentity, u64, u64, void*, u32);

namespace detail {
// The caller holds the node lock, has validated the range and clipped to EOF.
// Keep runs of consecutive misses together so ext2 can reuse its block mapper.
template<class Cache>
IoResult read_pages(Cache& cache, const BackendOps& ops, void* context, FileIdentity file,
                    u64 size, u64 offset, void* buffer, u32 bytes) {
  constexpr u32 page = 4096;
  struct Edge { u32 start, count; };
  Edge edges[2]{};
  u32 partial = 0;
  auto* out = static_cast<u8*>(buffer);
  auto read = [&](u64 at, void* dst, u32 length) {
    IoResult r = ops.read_at(context, file.object_key, at, dst, length);
    if (r.bytes > length) { return IoResult{Status::Corrupt, 0}; }
    return r;
  };
  auto valid = [&](u64 base) { return size - base < page ? (u32)(size - base) : page; };
  u32 done = 0;
  while (done < bytes) {
    if (cancelled()) { return {Status::Closed, done}; }
    typename Cache::Pin hit{};
    u32 end = done;
    while (end < bytes) {
      const u64 at = offset + end;
      if (cache.get(at / page, hit)) { break; }
      const u32 room = page - (u32)(at % page);
      end += bytes - end < room ? bytes - end : room;
    }
    if (end > done) {
      IoResult r = read(offset + done, out + done, end - done);
      if (r.status != Status::Ok || r.bytes != end - done) { return {r.status, done + r.bytes}; }
      if (cancelled()) { return {Status::Closed, end}; }
      while (done < end) {
        const u64 at = offset + done;
        const u32 within = (u32)(at % page), length = valid(at - within);
        const u32 n = end - done < length - within ? end - done : length - within;
        if (!within && n == length) { cache.put(at / page, out + done, length); }
        else { edges[partial++] = {done, n}; } // only the first and last pages
        done += n;
      }
    }
    if (end < bytes) {
      const u32 within = (u32)((offset + end) % page);
      const u32 n = bytes - end < page - within ? bytes - end : page - within;
      cache.copy(hit, within, out + end, n);
      done += n;
    }
  }

  // Only after satisfying the entire caller range may optional I/O begin.
  // Never replay a failed request or publish an incompletely filled page.
  if (partial && !cancelled()) {
    u8* scratch = cache.scratch();
    if (scratch) {
      for (u32 i = 0; i < partial && !cancelled(); ++i) {
        const Edge e = edges[i];
        const u64 at = offset + e.start;
        const u32 prefix = (u32)(at % page);
        const u64 base = at - prefix;
        const u32 length = valid(base), tail = prefix + e.count;
        if (prefix) {
          auto r = read(base, scratch, prefix);
          if (r.status != Status::Ok || r.bytes != prefix || cancelled()) { break; }
        }
        for (u32 j = 0; j < e.count; ++j) { scratch[prefix + j] = out[e.start + j]; }
        if (tail < length) {
          auto r = read(base + tail, scratch + tail, length - tail);
          if (r.status != Status::Ok || r.bytes != length - tail || cancelled()) { break; }
        }
        cache.put(base / page, scratch, length, tail);
      }
      cache.free_scratch(scratch);
    }
  }
  return {Status::Ok, done};
}
}
}
#endif
