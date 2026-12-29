#include "sdk-support.h"
#include "../../support/retired-file-wire.h"
static void versions() {
  const struct { RequestKind kind; u32 old_size, new_size; } cases[] = {
    {RequestKind::Read, sizeof(FileIo), sizeof(FileIoV2)}, {RequestKind::Write, sizeof(FileIo), sizeof(FileIoV2)},
    {RequestKind::Stat, sizeof(FileStat), sizeof(FileStatV2)}, {RequestKind::DirectoryRead, sizeof(DirPage), sizeof(DirPageV2)},
    {RequestKind::Stage, sizeof(StageSpec), sizeof(StageSpecV2)}, {RequestKind::Publish, sizeof(CommitInfo), sizeof(CommitInfoV2)},
    {RequestKind::Commit, sizeof(CommitInfo), sizeof(CommitInfoV2)},
    {RequestKind::DirectoryCommit, sizeof(CommitInfo), sizeof(CommitInfoV2)}};
  for (const auto& test : cases) {
    RequestLayout layout; OK(request_layout(test.kind, test.old_size, layout)); assert(layout == RequestLayout::Legacy);
    RequestSpec out;
    // Poison pointer: selection/rejection must not even read the short header.
    EXPECT(decode_file_request({test.kind, 1, {1, test.old_size}, {}}, (const void*)1, out), Status::NotSupported);
    OK(request_layout(test.kind, test.new_size, layout)); assert(layout == RequestLayout::V2);
    EXPECT(request_layout(test.kind, test.new_size - 1, layout), Status::Invalid);
  }
  Harness h; h.script().add(1, "file", NodeKind::Regular, "hello"); int file = h.open("file");
  // Directory header validation and retry/buffer limits belong to dirabi.
  // Keep the native SDK -> codec -> executor directory round trip below.
  for (u32 syscall : {SYS_FILE_READ_AT, SYS_FILE_WRITE_AT, SYS_FILE_STAT, SYS_FILE_STAGE, SYS_FILE_PUBLISH, SYS_FILE_COMMIT, SYS_DIRECTORY_COMMIT}) {
    u32 bytes = syscall == SYS_FILE_STAT || syscall == SYS_FILE_PUBLISH || syscall == SYS_FILE_COMMIT || syscall == SYS_DIRECTORY_COMMIT ? 56 : 32;
    for (u32 bad = 0; bad < 3; ++bad) {
      alignas(8) u8 header[56]{}; u32 size = bytes, version = FILE_V2_VERSION;
      if (bad == 0) { version = 99; } if (bad == 1) { --size; }
      std::memcpy(header, &size, 4); std::memcpy(header + 4, &version, 4);
      if (bad == 2 && syscall == SYS_FILE_STAT) { continue; } // No reserved input field.
      if (bad == 2) { header[bytes - 4] = 1; }
      u32 before = h.calls(); STATUS(h.call(syscall, (u32)file, h.address(header, bytes), bytes), S_INVALID); assert(h.calls() == before);
    }
  }
  FileStatV2 output{}; STATUS(h.client.stat(file, &output), S_OK); assert(output.length == 5 && output.allocated_bytes == 4096);
  auto before = output; STATUS(h.client.stat(99999, &output), S_BADHANDLE); assert(std::memcmp(&before, &output, sizeof(output)) == 0);
  h.fail_prepare = 1; u32 calls = h.calls(); STATUS(h.client.stat(file, &output), S_NOMEM);
  assert(h.calls() == calls && std::memcmp(&before, &output, sizeof(output)) == 0); h.fail_prepare = 0;
  // Metadata codecs preserve the shared directory wire format and old requests
  // are selected before preparation; no fake v1 support in the new core.
  STATUS(h.call(SYS_DIR_READ, 1, 1, sizeof(DirPage)), S_NOTSUPPORTED); assert(!h.prepares);
  u8 data[64]{}; DirPageV2 page{sizeof(page), 2, h.address(data, sizeof(data)), sizeof(data)};
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_NOTSUPPORTED); // Backend lacks optional iterate.
  h.base.backend.ops.iterate = Harness::iterate; u32 stats = h.script().stats, loads = h.script().loads;
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_OK);
  assert(page.done && page.count == 1 && page.used == 32 && h.script().stats == stats && h.script().loads == loads);
  pavonis::directory_v2::EntryView entry{}; STATUS(pavonis::directory_v2::entry(data, page.used, entry), S_OK);
  assert(entry.name_bytes == 4 && std::memcmp(entry.name, "file", 4) == 0);
  for (int status : {S_READONLY, S_NOSPC, S_CORRUPT, S_FILETOOLARGE, S_IO}) {
    struct FailedTransport { int status; u32 address(const void*, u32) { return 1; } int call(u32,u32,u32,u32) { return status; } } transport{status};
    sdk::Client client(transport); char byte = 0; STATUS(client.read(1, 0, &byte, 1), status);
  }
  struct BrokenTransport {
    void* header = nullptr;
    u32 address(const void* p, u32) { header = (void*)p; return 1; }
    int call(u32 syscall, u32, u32, u32) {
      if (syscall == SYS_FILE_STAT) {
        FileStatV2 bad{sizeof(bad), 2, FILE_REGULAR, 2, 1, 4096, 1, 1, 1}; std::memcpy(header, &bad, sizeof(bad));
      } else {
        CommitInfoV2 bad{sizeof(bad), 2, 1, 1, 1, 1, 1, 0, 0, 0}; std::memcpy(header, &bad, sizeof(bad));
      }
      return S_OK;
    }
  } broken;
  sdk::Client checked(broken); before = output; STATUS(checked.stat(1, &output), S_CORRUPT);
  assert(std::memcmp(&before, &output, sizeof(output)) == 0);
  CommitInfoV2 commit{}; auto prior = commit; STATUS(checked.commit(1, &commit), S_CORRUPT);
  assert(std::memcmp(&prior, &commit, sizeof(commit)) == 0);
}
static void names() {
  Harness h; std::string prefix(254, 'x'), a = prefix + "a", b = prefix + "b";
  h.script().add(1, a, NodeKind::Regular, "A"); h.script().add(1, b, NodeKind::Regular, "B");
  int first = h.open(a), second = h.open(b); assert(!sdk::same_file(h.metadata(first), h.metadata(second)));
  char byte = 0; assert(h.client.read(first, 0, &byte, 1) == 1 && byte == 'A');
  assert(h.client.read(second, 0, &byte, 1) == 1 && byte == 'B');
  for (const auto& path : {std::string(256, 'x'), std::string("prefix/") + std::string(256, 'x'), std::string()}) {
    u32 before = h.calls(); STATUS(h.client.open(1, path.c_str(), FS_READ), path.empty() ? S_INVALID : S_NAMETOOLONG); assert(h.calls() == before);
  }
  std::string longest;
  while (longest.size() + 2 + a.size() <= FILE_V2_PATH_BYTES - 1) { longest += "./"; }
  longest += a; assert(longest.size() == 4095); int wide = h.open(longest); assert(sdk::same_file(h.metadata(first), h.metadata(wide)));
  longest += '/'; u32 before = h.calls(); STATUS(h.client.open(1, longest.c_str(), FS_READ), S_NAMETOOLONG); assert(h.calls() == before);
  std::string raw("a\\:\1", 4); h.script().add(1, raw, NodeKind::Regular, "raw"); assert(h.open(raw) > 0);
  h.script().add(1, "regular", NodeKind::Regular); STATUS(h.client.open(1, "missing/../regular", FS_READ), S_NOTFOUND);
  STATUS(h.client.open(1, "regular/../regular", FS_READ), S_NOTDIR);
  STATUS(h.client.rename(1, b.c_str(), 1, "renamed"), S_OK); STATUS(h.client.remove(1, "renamed"), S_OK);
  STATUS(h.client.open(1, "renamed", FS_READ), S_NOTFOUND);
}
static void ranges() {
  Harness h; h.script().add(1, "file"); int file = h.open("file"); const u64 offset = 0xfffffffeull;
  const char text[] = "CROSS"; assert(h.client.write(file, offset, text, 5) == 5); assert(h.script().last_offset == offset);
  auto stat = h.metadata(file); assert(stat.length == 0x100000003ull && stat.allocated_bytes == 8192 && stat.object_key > 0xffffffffull);
  char buffer[8]{}; assert(h.client.read(file, offset, buffer, 5) == 5 && std::memcmp(buffer, text, 5) == 0);
  assert(h.client.read(file, 0x80000000ull, buffer, 5) == 5 && buffer[0] == 0 && buffer[4] == 0);
  assert(h.client.append(file, "!", 1) == 1 && h.script().last_offset == stat.length);
  u32 before = h.calls(); STATUS(h.client.write(file, 1, "!", 1, FILE_IO_APPEND), S_INVALID);
  STATUS(h.client.read(file, ~0ull, buffer, 1), S_FILETOOLARGE);
  STATUS(h.client.read(file, 0, buffer, FILE_V2_IO_MAX + 1), S_LIMIT); assert(h.calls() == before);
  FileIoV2 raw{sizeof(raw), 2, ~0ull, h.address(buffer, sizeof(buffer)), 1, 0, 0}; before = h.calls();
  STATUS(h.call(SYS_FILE_READ_AT, (u32)file, h.address(&raw, sizeof(raw)), sizeof(raw)), S_FILETOOLARGE); assert(h.calls() == before);
  raw.offset = 0; raw.flags = FILE_IO_APPEND;
  STATUS(h.call(SYS_FILE_READ_AT, (u32)file, h.address(&raw, sizeof(raw)), sizeof(raw)), S_INVALID);
  raw.flags = 0; raw.buffer = h.address(&raw, sizeof(raw)); STATUS(h.call(SYS_FILE_WRITE_AT, (u32)file, raw.buffer, sizeof(raw)), S_INVALID);
  std::vector<u8> large(FILE_V2_IO_MAX, 'm'); assert(h.client.write(file, 0x200000000ull, large.data(), (u32)large.size()) == (int)large.size());
  h.script().max_size = 0x200010000ull;
  STATUS(h.client.write(file, 0x300000000ull, "x", 1), S_FILETOOLARGE);
  h.script().write_error = Status::NoSpace; STATUS(h.client.write(file, 0, "x", 1), S_NOSPC);
  h.script().write_error = Status::Ok;
  h.script().short_read = 2; assert(h.client.read(file, offset, buffer, 5) == 2);

  std::memset(buffer, '#', sizeof(buffer)); h.script().read_error = Status::Io;
  u32 reads = h.script().reads;
  int received = h.client.read(file, offset, buffer, 5); assert(received == 2);
  assert(h.last.status == Status::Io && h.script().reads == reads + 1);
  assert(std::memcmp(buffer, "CR#", 3) == 0);
  h.script().short_read = 0;
  STATUS(h.client.read(file, offset + received, buffer + received, 5 - received), S_IO);
  h.script().short_read = 2; h.script().overread = true;
  STATUS(h.client.read(file, offset + received, buffer + received, 5 - received), S_CORRUPT);
  h.script().short_read = ~0u; h.script().overread = false; h.script().read_error = Status::Ok;
  assert(h.client.read(file, offset + received, buffer + received, 5 - received) == 3);
  assert(std::memcmp(buffer, text, 5) == 0);
  // The backend completed a read, but its output mapping disappeared at copyout.
  // Do not turn the undelivered prefix into a positive v2 byte count or retry.
  std::memset(buffer, '#', sizeof(buffer)); h.fail_prepare = 3;
  reads = h.script().reads;
  STATUS(h.client.read(file, offset, buffer, 5), S_NOMEM);
  assert(!h.last.bytes && h.script().reads == reads + 1);
  assert(std::memcmp(buffer, "#####", 5) == 0); h.fail_prepare = 0;
}
static void partial_append() {
  Harness h; h.script().add(1, "log", NodeKind::Regular, "before:");
  int file = h.open("log"); auto before = h.metadata(file);
  const char text[] = "HELLO";
  h.script().short_write = 3; h.script().write_error = Status::NoSpace;
  u32 writes = h.script().writes;
  int written = h.client.append(file, text, sizeof(text) - 1); assert(written == 3);
  assert(h.last.status == Status::NoSpace && h.script().writes == writes + 1);
  auto partial = h.metadata(file); assert(partial.length == before.length + 3 && partial.change > before.change);

  const u32 remaining = sizeof(text) - 1 - written;
  h.script().short_write = 0;
  STATUS(h.client.append(file, text + written, remaining), S_NOSPC);
  auto blocked = h.metadata(file); assert(blocked.length == partial.length && blocked.change == partial.change);
  h.script().short_write = ~0u; h.script().write_error = Status::Ok;
  assert(h.client.append(file, text + written, remaining) == (int)remaining && h.script().last_offset == partial.length);
  char buffer[16]{};
  assert(h.client.read(file, 0, buffer, sizeof(buffer)) == 12 && std::strcmp(buffer, "before:HELLO") == 0);
}
static void identity() {
  if (registry.mounts.last < 0x100000000ull) { registry.mounts.last = 0x100000000ull; }
  Harness h; u64 key = h.script().add(1, "file", NodeKind::Regular, "payload"); h.script().alias(1, "alias", key);
  int file = h.open("file"), alias = h.open("alias"); auto a = h.metadata(file), b = h.metadata(alias);
  assert(a.mount_id > 0xffffffffull && a.object_key > 0xffffffffull && sdk::same_file(a, b));
  // cp's shared identity predicate rejects same inode through another name.
  int copy_status = sdk::same_file(a, b) ? S_INVALID : S_OK; STATUS(copy_status, S_INVALID);
  int directory = h.mount_extra(true); h.extra->script.add(1, "file", NodeKind::Regular, "payload");
  int other = h.client.open(directory, "file", FS_READ | FS_WRITE); assert(other > 0); auto c = h.metadata(other);
  assert(c.object_key == a.object_key && c.mount_id != a.mount_id && c.readonly && !sdk::same_file(a, c));
  STATUS(h.client.write(other, 0, "x", 1), S_READONLY);
  b.object_key = 0; assert(!sdk::same_file(a, b));
}
static void stage_token() {
  Harness h; h.script().add(1, "file", NodeKind::Regular, "OLD"); h.script().alias(1, "alias", Script::key(2));
  Access::get(h.base.backend.mount)->changes.last = 0x200000000ull;
  int original = h.open("file"), alias = h.open("alias"); auto old = h.metadata(original); assert(old.change > 0xffffffffull);
  u32 stages = h.script().stages;
  STATUS(h.client.stage(1, "file", 0, old.change), S_INVALID);
  STATUS(h.client.stage(1, "absent", original, old.change, FILE_STAGE_EXPECT_ABSENT), S_INVALID); assert(h.script().stages == stages);
  int stage = h.client.stage(1, "file", original, old.change); assert(stage > 0);
  h.close(original); assert(h.client.append(stage, "NEW", 3) == 3);
  auto private_stat = h.metadata(stage); assert(private_stat.kind == FILE_STAGING && private_stat.change > 0xffffffffull);
  CommitInfoV2 info{}; STATUS(h.client.commit(stage, &info), S_AGAIN); assert(!info.published && !info.durable && !info.commit_sequence);
  h.script().publish_after = Status::Io; STATUS(h.client.publish(stage, &info), S_IO);
  assert(info.published && !info.durable && info.change > 0xffffffffull && info.object_key == private_stat.object_key);
  u32 published = h.script().publications; h.script().publish_after = Status::Ok;
  STATUS(h.client.publish(stage, &info), S_OK); assert(h.script().publications == published);
  h.script().commit_error = Status::Io; STATUS(h.client.commit(stage, &info), S_IO); assert(info.published && !info.durable);
  h.script().commit_error = Status::Ok; h.base.backend.ops.commit = [](void*) { return CommitResult{Status::Ok, 0}; };
  STATUS(h.client.commit(stage, &info), S_CORRUPT); assert(!info.durable && !info.commit_sequence);
  h.base.backend.ops.commit = Script::commit; STATUS(h.client.commit(stage, &info), S_OK);
  assert(info.durable && info.commit_sequence > 0xffffffffull); u64 sequence = info.commit_sequence; u32 commits = h.script().commits;
  STATUS(h.client.commit(stage, &info), S_OK); assert(h.script().commits == commits && info.commit_sequence == sequence);
  int current = h.open("file"); char buffer[4]{};
  assert(h.client.read(current, 0, buffer, 3) == 3 && std::memcmp(buffer, "NEW", 3) == 0);
  assert(h.client.read(alias, 0, buffer, 3) == 3 && std::memcmp(buffer, "OLD", 3) == 0);
  assert(h.client.write(current, 0, "x", 1) == 1); STATUS(h.client.commit(stage, &info), S_CHANGED);
  assert(info.durable && info.commit_sequence == sequence);
  auto before = info; STATUS(h.client.publish(9999, &info), S_BADHANDLE); assert(std::memcmp(&before, &info, sizeof(info)) == 0);
  STATUS(h.client.stage(1, "file", original, old.change), S_BADHANDLE);
  STATUS(h.client.stage(1, "file", current, old.change), S_CHANGED);
  int absent = h.client.stage(1, "created", 0, 0, FILE_STAGE_EXPECT_ABSENT); assert(absent > 0);
  h.fail_prepare = 1; published = h.script().publications; STATUS(h.client.publish(absent, &info), S_NOMEM);
  assert(h.script().publications == published && std::memcmp(&before, &info, sizeof(info)) == 0); h.fail_prepare = 0;
  STATUS(h.client.publish(absent, &info), S_OK); STATUS(h.client.commit(absent, &info), S_OK);
}
static void directory_commit() {
  Harness h;
  h.script().add(1, "work", NodeKind::Directory);
  h.script().add(1, "log", NodeKind::Regular, "before");
  int directory = h.open("work", FS_COMMIT, OPEN_DIRECTORY), file = h.open("log");
  int readonly = h.mount_extra(true);
  int restricted = h.client.open(readonly, ".", FS_LOOKUP | FS_ENUM, OPEN_DIRECTORY); assert(restricted > 0);
  CommitInfoV2 info{};
  auto commit = [&] {
    auto stat = h.metadata(directory);
    u64 previous = info.commit_sequence;
    u32 calls = h.calls();
    STATUS(h.client.commit_directory(directory, &info), S_OK);
    assert(info.published && info.durable && info.status == S_OK && info.commit_sequence > previous);
    assert(info.mount_id == stat.mount_id && info.object_key == stat.object_key && info.change == stat.change);
    assert(h.calls() == calls + 1 && !h.extra->script.commits);
  };
  int child = h.open("work/new", FS_LOOKUP, OPEN_CREATE | OPEN_DIRECTORY);
  STATUS(h.client.close(child), S_OK); commit();
  const u64 first_change = info.change;
  assert(h.client.append(file, "!", 1) == 1); commit();
  assert(info.change == first_change); // A change elsewhere on the volume also requires a commit.
  STATUS(h.client.rename(1, "work/new", 1, "work/renamed"), S_OK); commit();
  STATUS(h.client.remove(1, "work/renamed", true), S_OK); commit();
  assert(h.script().commits == 4);

  const auto saved = info;
  u32 calls = h.calls();
  STATUS(h.call(SYS_DIRECTORY_COMMIT, directory, 1, sizeof(CommitInfo)), S_NOTSUPPORTED);
  assert(!h.prepares && h.calls() == calls);
  h.fail_prepare = 1;
  STATUS(h.client.commit_directory(directory, &info), S_NOMEM);
  assert(!h.last.execution_started && h.calls() == calls);
  assert(std::memcmp(&saved, &info, sizeof(info)) == 0); h.fail_prepare = 0;

  int stage = h.client.stage(1, "draft", 0, 0, FILE_STAGE_EXPECT_ABSENT); assert(stage > 0);
  int closed = h.open("work", FS_COMMIT, OPEN_DIRECTORY); STATUS(h.client.close(closed), S_OK);
  calls = h.calls();
  for (int handle : {file, stage, restricted, closed}) {
    STATUS(h.client.commit_directory(handle, &info), S_BADHANDLE);
    assert(std::memcmp(&saved, &info, sizeof(info)) == 0);
    CommitInfoV2 wire{sizeof(wire), FILE_V2_VERSION}; const auto before = wire;
    STATUS(h.call(SYS_DIRECTORY_COMMIT, handle, h.address(&wire, sizeof(wire)), sizeof(wire)), S_BADHANDLE);
    assert(std::memcmp(&wire, &before, sizeof(wire)) == 0);
  }
  STATUS(h.client.commit(directory, &info), S_BADHANDLE);
  STATUS(h.client.commit(file, &info), S_BADHANDLE);
  assert(std::memcmp(&saved, &info, sizeof(info)) == 0 && h.calls() == calls && !h.extra->script.commits);

  auto failure = [&](int handle, int status) {
    const auto stat = h.metadata(handle);
    STATUS(h.client.commit_directory(handle, &info), status);
    assert(info.published && !info.durable && !info.commit_sequence && info.status == status);
    assert(info.mount_id == stat.mount_id && info.object_key == stat.object_key && info.change == stat.change);

  };
  failure(readonly, S_READONLY); assert(!h.extra->script.commits);
  h.base.backend.ops.commit = nullptr;
  failure(directory, S_NOTSUPPORTED); assert(h.script().commits == 4);
  h.base.backend.ops.commit = [](void*) { return CommitResult{Status::Ok, 0}; };
  failure(directory, S_CORRUPT);
  h.base.backend.ops.commit = Script::commit;
  h.script().commit_error = Status::Io;
  failure(directory, S_IO); assert(h.script().commits == 5);
  failure(directory, S_IO); assert(h.script().commits == 6);
}
int main() {
  versions(); assert(!allocations); std::puts("PASS vfs.sdk.versions");
  names(); assert(!allocations); std::puts("PASS vfs.sdk.names");
  ranges(); partial_append(); assert(!allocations); std::puts("PASS vfs.sdk.ranges");
  identity(); assert(!allocations); std::puts("PASS vfs.sdk.identity");
  stage_token(); directory_commit(); assert(!allocations); std::puts("PASS vfs.sdk.stage-token");
}
