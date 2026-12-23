#include "directory.h"
#include "internal.h"

namespace vfs {
namespace {
void copy(void* destination, const void* source, u32 bytes) {
  for (u32 i = 0; i < bytes; ++i) { static_cast<u8*>(destination)[i] = static_cast<const u8*>(source)[i]; }
}
bool valid_entry(u64 key, NodeKind kind, Name name) {
  if (!key || !name.bytes || !name.length || name.length > NameMax ||
      (u32)kind > (u32)NodeKind::Other) { return false; }
  for (u32 i = 0; i < name.length; ++i) {
    if (!name.bytes[i] || name.bytes[i] == '/') { return false; }
  }
  return true;
}
}
bool DirectorySink::scan(u32 bytes) {
  if (stop_ != Stop::None) { return false; }
  if (!bytes) { return stop(Stop::Corrupt); }
  if (bytes > remaining_scan_) { return stop(Stop::ScanSpent); }
  remaining_scan_ -= bytes; return true;
}
bool DirectorySink::emit(u64 key, u64 next, NodeKind kind, Name name) {
  if (stop_ != Stop::None) { return false; }
  if (next <= cursor_ || !valid_entry(key, kind, name)) { return stop(Stop::Corrupt); }
  u32 bytes = (sizeof(DirEntryV2) + name.length + 1 + 7) & ~7u;
  if (bytes > capacity_ - used_) { return stop(Stop::PageFull); }
  auto* record = data_ + used_;
  for (u32 i = 0; i < bytes; ++i) { record[i] = 0; }
  DirEntryV2 header{key, next, bytes, (u16)name.length, (u8)kind, 0};
  copy(record, &header, sizeof(header));
  copy(record + sizeof(header), name.bytes, name.length);
  used_ += bytes; ++count_; cursor_ = next;
  return true;
}
bool DirectorySink::skip(u64 next) {
  if (stop_ != Stop::None) { return false; }
  if (next <= cursor_) { return stop(Stop::Corrupt); }
  cursor_ = next; return true;
}
void DirectorySink::end() {
  if (stop_ == Stop::None) { stop_ = Stop::End; }
}
Status decode_directory_request(const RequestInput& input, const void* bytes, RequestSpec& out) {
  if (input.kind != RequestKind::DirectoryRead || input.header.bytes != sizeof(DirPageV2) || !bytes) { return Status::Invalid; }
  DirPageV2 page{}; copy(&page, bytes, sizeof(page));
  if (page.size != sizeof(page) || page.version != DIRECTORY_V2_VERSION || page.reserved) { return Status::Invalid; }
  if (page.capacity > IoMax) { return Status::Limit; }
  RequestSpec result;
  result.data = {page.capacity ? page.buffer : 0, page.capacity}; result.output = input.header; result.cursor = page.cursor;
  out = result; return Status::Ok;
}
void encode_directory_result(const RequestOutcome& outcome, void* output, u32 bytes) {
  if (!output || bytes != sizeof(DirPageV2) || outcome.status != Status::Ok) { return; }
  auto* header = static_cast<u8*>(output);
  const DirectoryProgress& progress = outcome.directory;
  u32 done = progress.done ? 1 : 0;
  copy(header + __builtin_offsetof(DirPageV2, used), &progress.used, sizeof(u32));
  copy(header + __builtin_offsetof(DirPageV2, count), &progress.count, sizeof(u32));
  copy(header + __builtin_offsetof(DirPageV2, done), &done, sizeof(u32));
  copy(header + __builtin_offsetof(DirPageV2, cursor), &progress.cursor, sizeof(u64));
}
Status read_directory(const NodeRef& ref, u64 cursor, void* data, u32 capacity, DirectoryProgress& out) {
  detail::NodeLocks locks(detail::Access::get(ref)); if (!locks) { return Status::Closed; }
  if (capacity > IoMax) { return Status::Limit; }
  if (capacity && !data) { return Status::Invalid; }
  auto* node = detail::Access::get(ref);
  if (!node) { return Status::BadHandle; }
  if (node->kind != NodeKind::Directory) { return Status::NotDirectory; }
  Status status = operation_status(ref, Operation::Iterate);
  if (status != Status::Ok) { return status; }
  using Stop = DirectorySink::Stop;
  DirectorySink sink(data, capacity, cursor);
  status = node->mount->ops->iterate(node->mount->context, node->key, cursor, sink);
  if (sink.stop_ == Stop::Corrupt || (status == Status::Ok && sink.stop_ == Stop::None)) {
    status = Status::Corrupt;
  }
  const bool done = status == Status::Ok && sink.stop_ == Stop::End;
  if (!done && sink.cursor_ == cursor) {
    if (status != Status::Ok) { return status; }
    return sink.stop_ == Stop::PageFull ? Status::Limit : Status::Again;
  }
  // The next page retries at the first unfinished position, even after an error.
  out = {sink.cursor_, sink.used_, sink.count_, done}; return Status::Ok;
}
}
