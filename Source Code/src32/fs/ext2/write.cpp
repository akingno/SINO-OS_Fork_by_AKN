#include "write.h"
#include "../../mm/kmalloc.h"
namespace fs::ext2::write {
namespace {
u16 get16(const u8* p) { return p[0] | (u16)p[1] << 8; }
void put16(u8* p, u16 n) { p[0] = (u8)n; p[1] = (u8)(n >> 8); }
Status exact_write(Filesystem& f, Session& session, u64 offset, const void* bytes, u32 length) {
  IoResult result = f.volume.write(offset, bytes, length);
  if (result.status != Status::Ok || result.bytes != length) {
    return failed(session, result.status == Status::Ok ? Status::Io : result.status);
  }
  return Status::Ok;
}
Status flush(Filesystem& f, Session& session) {
  Status result = f.volume.flush(); return result == Status::Ok ? result : failed(session, result);
}
Status state_write(Filesystem& f, Session& session, bool clean) {
  IoResult read = f.volume.read(1024, session.superblock, 1024);
  if (read.status != Status::Ok || read.bytes != 1024) { return failed(session, read.status == Status::Ok ? Status::Io : read.status); }
  const u16 original = get16(session.superblock + 58);
  const u16 state = clean ? original | 1u : original & ~1u;
  put16(session.superblock + 58, state);
  // Linux preserves backup counters and state during ordinary mutations.
  Status result = exact_write(f, session, 1024, session.superblock, 1024);
  if (result != Status::Ok) { return result; }
  result = flush(f, session);
  if (result == Status::Ok) { f.state = state; }
  return result;
}
}
Status failed(Session& session, Status error) {
  if (session.state != State::Faulted) {
    session.first_error = error == Status::Ok ? Status::Io : error;
    session.state = State::Faulted;
  }
  return session.first_error;
}
Status access(const Session& session) { return session.state == State::Faulted ? session.first_error : Status::Ok; }
Status open(Filesystem& f, Session& session) {
  if (!f.groups || !f.volume.valid() || f.volume.readonly() || session.superblock) { return Status::Invalid; }
  if ((f.state & 3) != 1) { return Status::Corrupt; }
  u8* buffer = static_cast<u8*>(kmalloc(1024)); if (!buffer) { return Status::NoMemory; }
  IoResult result = f.volume.read(1024, buffer, 1024);
  if (result.status != Status::Ok || result.bytes != 1024) {
    kfree(buffer); return result.status == Status::Ok ? Status::Io : result.status;
  }
  if (get16(buffer + 56) != 0xef53 || (get16(buffer + 58) & 3) != 1) { kfree(buffer); return Status::Corrupt; }
  session.superblock = buffer; session.state = State::Clean; session.first_error = Status::Ok;
  return Status::Ok;
}
void close(Session& session) { kfree(session.superblock); session.superblock = nullptr; }
Status dirty(Filesystem& f, Session& session) {
  if (!session.superblock) { return Status::Invalid; }
  Status result = access(session); if (result != Status::Ok) { return result; }
  if (session.state == State::Dirty) { return Status::Ok; }
  if (session.state != State::Clean) { return Status::Busy; }
  session.state = State::DirtyPending;
  result = state_write(f, session, false);
  if (result == Status::Ok) { session.state = State::Dirty; }
  return result;
}
CommitResult commit(Filesystem& f, Session& session) {
  if (!session.superblock) { return {Status::Invalid, 0}; }
  Status result = access(session); if (result != Status::Ok) { return {result, 0}; }
  if (session.sequence == ~0ull) { return {Status::Limit, 0}; }
  if (session.state != State::Clean && session.state != State::Dirty) { return {Status::Busy, 0}; }
  result = flush(f, session); if (result != Status::Ok) { return {result, 0}; }
  if (session.state == State::Dirty && !session.private_inodes && !session.unlinked_pins &&
      !session.reclaim_tasks && !session.repair_records) {
    session.state = State::CleanPending;
    result = state_write(f, session, true);
    if (result != Status::Ok) { return {result, 0}; }
    session.state = State::Clean;
  }
  return {Status::Ok, ++session.sequence};
}
u64 maximum_length(u32 bytes) {
  if (bytes != 1024 && bytes != 2048 && bytes != 4096) { return 0; }
  const u32 pointer_shift = bytes == 1024 ? 8 : bytes == 2048 ? 9 : 10;
  const u64 n = bytes / 4, limit = 0xffffffffull >> (pointer_shift - 7);
  const u64 tree = 12 + n + n*n + n*n*n, metadata = 3 + 2*n + n*n;
  if (tree + metadata <= limit) { return tree * bytes; }
  u64 left = limit - 12 - n, overhead = 1;
  if (left < n*n) { overhead += 1 + ((left + n - 1) >> pointer_shift); }
  else { overhead += 1 + n; left -= n*n; overhead += 1 + ((left + n - 1) >> pointer_shift) + ((left + n*n - 1) >> (2*pointer_shift)); }
  return (limit - overhead) * bytes;
}
Status calendar_seconds(u32 year, u32 month, u32 day, u32 hour, u32 minute, u32 second, u32& out) {
  if (year < 1970 || year > 2106 || !month || month > 12 || !day || hour > 23 || minute > 59 || second > 59) { return Status::Invalid; }
  const u32 lengths[] = {31,28,31,30,31,30,31,31,30,31,30,31};
  const bool leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
  if (day > lengths[month - 1] + (month == 2 && leap ? 1u : 0u)) { return Status::Invalid; }
  u64 days = 0;
  for (u32 y = 1970; y < year; ++y) { days += 365 + (y % 4 == 0 && (y % 100 != 0 || y % 400 == 0) ? 1 : 0); }
  for (u32 m = 1; m < month; ++m) { days += lengths[m - 1] + (m == 2 && leap ? 1u : 0u); }
  const u64 seconds = (days + day - 1) * 86400 + hour * 3600 + minute * 60 + second;
  if (seconds > 0xffffffffull) { return Status::FileTooLarge; }
  out = (u32)seconds; return Status::Ok;
}
}
