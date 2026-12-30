#ifndef PAVONIS_USER_DIRECTORY_V2_H
#define PAVONIS_USER_DIRECTORY_V2_H
#include "../../../src32/api.h"

// Portable SDK byte helpers; no syscall or host runtime dependencies. B's SDK
// wrapper calls read_page using SYS_DIR_READ, C's clients share this iterator.
namespace pavonis::directory_v2 {
constexpr u32 record_bytes(u32 name_bytes) { return (sizeof(DirEntryV2) + name_bytes + 1 + 7) & ~7u; }
inline u64 integer(const u8* bytes, u32 count) {
  u64 result = 0;
  for (u32 i = 0; i < count; ++i) { result |= (u64)bytes[i] << (8 * i); }
  return result;
}
struct EntryView {
  u64 object_key, next_cookie;
  u32 record_bytes;
  u16 name_bytes;
  DirectoryKindV2 kind;
  const char* name;
};
inline int entry(const u8* data, u32 remaining, EntryView& out) {
  if (!data || remaining < sizeof(DirEntryV2)) { return S_CORRUPT; }
  EntryView value{integer(data, 8), integer(data + 8, 8), (u32)integer(data + 16, 4),
      (u16)integer(data + 20, 2), (DirectoryKindV2)data[22], (const char*)data + sizeof(DirEntryV2)};
  if (!value.object_key || !value.name_bytes || value.name_bytes > DIRECTORY_V2_NAME_MAX ||
      value.record_bytes != record_bytes(value.name_bytes) || value.record_bytes > remaining ||
      data[23] || data[22] > (u8)DirectoryKindV2::Other) { return S_CORRUPT; }
  for (u32 i = 0; i < value.name_bytes; ++i) {
    if (!value.name[i] || value.name[i] == '/') { return S_CORRUPT; }
  }
  for (u32 i = sizeof(DirEntryV2) + value.name_bytes; i < value.record_bytes; ++i) {
    if (data[i]) { return S_CORRUPT; }
  }
  out = value; return S_OK;
}
inline int validate_page(const DirPageV2& page, const void* data, u32 available, u64 previous_cursor) {
  if (page.size != sizeof(page) || page.version != DIRECTORY_V2_VERSION || page.reserved || page.done > 1 ||
      page.capacity > DIRECTORY_V2_IO_MAX || page.capacity > available || page.used > page.capacity ||
      (page.used & 7) || page.count > page.used / record_bytes(1) || (page.used && !data) ||
      page.cursor < previous_cursor || (!page.done && !page.count && page.cursor == previous_cursor)) { return S_CORRUPT; }
  u32 offset = 0; u64 cookie = previous_cursor;
  for (u32 i = 0; i < page.count; ++i) {
    EntryView value{};
    int status = entry(static_cast<const u8*>(data) + offset, page.used - offset, value);
    if (status != S_OK || value.next_cookie <= cookie) { return S_CORRUPT; }
    offset += value.record_bytes; cookie = value.next_cookie;
  }
  return offset == page.used && page.cursor >= cookie ? S_OK : S_CORRUPT;
}
class Iterator {
  const u8* data_ = nullptr;
  u32 offset_ = 0, remaining_ = 0, used_ = 0;
  int status_ = S_INVALID;
public:
  int reset(const DirPageV2& page, const void* data, u32 available, u64 previous_cursor) {
    status_ = validate_page(page, data, available, previous_cursor);
    offset_ = 0; remaining_ = status_ == S_OK ? page.count : 0;
    used_ = status_ == S_OK ? page.used : 0;
    data_ = static_cast<const u8*>(data); return status_;
  }
  bool next(EntryView& out) {
    if (status_ != S_OK || !remaining_) { return false; }
    // reset validated the complete immutable batch before exposing any entry.
    const u8* record = data_ + offset_;
    status_ = entry(record, used_ - offset_, out);
    if (status_ != S_OK) { remaining_ = 0; return false; }
    offset_ += out.record_bytes; --remaining_; return true;
  }
  int status() const { return status_; }
};
template<typename Read> int read_page(Read&& read, DirPageV2& page, void* data, u32 available) {
  const DirPageV2 request = page;
  if (request.size != sizeof(request) || request.version != DIRECTORY_V2_VERSION || request.reserved ||
      request.capacity > available || request.capacity > DIRECTORY_V2_IO_MAX) { return S_INVALID; }
  for (u32 attempt = 0; attempt < 3; ++attempt) {
    DirPageV2 response = request;
    int status = read(response);
    if (status == S_AGAIN) { continue; }
    if (status != S_OK) { return status; }
    if (response.buffer != request.buffer || response.capacity != request.capacity) { return S_CORRUPT; }
    status = validate_page(response, data, available, request.cursor);
    if (status != S_OK) { return status; }
    page = response; return S_OK;
  }
  return S_AGAIN;
}
// One borrowed page per active scan. A caller lending its buffer to another
// directory saves position() and resets here before resuming the pinned handle.
class Reader {
  Iterator entries_;
  u64 cursor_=0, next_=0;
  bool done_=false;
  u32 pages_=0;
public:
  void reset(u64 cookie=0) {
    entries_={};
    cursor_=next_=cookie;
    pages_=0;
    done_=false;
  }
  u64 position() const { return next_; }
  template<class Client>
  int next(Client& client,int dir,void* buffer,u32 bytes,EntryView& result,bool& present,u32 limit=0) {
    present=false;
    for (;;) {
      if (pages_) {
        if (entries_.next(result)) {
          next_=result.next_cookie;
          present=true;
          return S_OK;
        }
        if (entries_.status()!=S_OK) { return entries_.status(); }
        next_=cursor_;
        if (done_) { return S_OK; }
      }
      if (limit && pages_==limit) { return S_LIMIT; }
      auto page=client.directory_page(buffer,bytes,cursor_);
      int rc=client.directory(dir,page,buffer,bytes);
      if (rc!=S_OK) { return rc; }
      rc=entries_.reset(page,buffer,bytes,cursor_);
      if (rc!=S_OK) { return rc; }
      ++pages_;
      cursor_=page.cursor;
      done_=page.done;
    }
  }
};
inline bool special(const char* name) {
  return name[0]=='.' && (!name[1] || (name[1]=='.' && !name[2]));
}

}
#endif
