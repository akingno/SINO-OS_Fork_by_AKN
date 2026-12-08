#include "../../../host/vfs/range-support.h"
#include "../../../../src32/vfs/abi.h"
#include "../../../../src32/vfs/open_file.h"
#include "../../../../user/file_v2.h"
namespace sdk = sino::file_v2;
#define STATUS(expr, wanted) expect((Status)(expr), (Status)(wanted), __LINE__)
struct Harness {
  struct Region { u32 address, bytes; const void* pointer; };
  struct Slot {
    OpenFile* payload = nullptr;
    u32 handle = 0, rights = 0, leases = 0, cursor = 0;
    bool visible = false;
    Status error = Status::Ok;
  };
  Fixture base;
  Backend* extra = nullptr;
  std::vector<Region> regions;
  Slot slots[64];
  u32 next_address = 0x10000, next_handle = 1, prepares = 0, fail_prepare = 0, acquired = 0;
  RequestOutcome last;
  RequestLayout layout = RequestLayout::Shared;
  RequestAdapter adapter{this, prepare, copy_path, decode, encode, acquire, drop, reserve, cancel, publish};
  sdk::Client<Harness> client{*this};
  Harness() {
    OpenCleanup cleanup;
    OK(allocate_open_file(BindingKind::Directory, FS_RIGHTS, cleanup, {}, slots[0].payload));
    slots[0].handle = next_handle++; slots[0].rights = FS_RIGHTS;
    ReservedOpen storage; OK(open_file_reservation(*slots[0].payload, 1, storage));
    OK(bind_directory_authority(base.root, FS_RIGHTS, *storage.directory));
    assert(publish_open_file(*slots[0].payload)); slots[0].visible = true;
  }
  ~Harness() {
    assert(!acquired); fail_allocation = -1;
    for (auto& slot : slots) { if (slot.payload) { close_open_file(slot.payload); slot.visible = false; } }
    drain(); delete extra;
  }
  Script& script() { return base.backend.script; }
  u32 calls() const {
    const auto& s = base.backend.script;
    return s.loads + s.stats + s.reads + s.writes + s.creates + s.removes + s.renames + s.lookups + s.parents +
        s.truncates + s.stages + s.publications + s.commits + s.iterations;
  }
  u32 address(const void* pointer, u32 bytes) {
    if (!pointer) { return 0; }
    if (!bytes) { bytes = (u32)std::strlen((const char*)pointer) + 1; }
    for (auto& r : regions) { if (r.pointer == pointer) { r.bytes = bytes; return r.address; } }
    u32 address = next_address; next_address += (bytes + 31) & ~15u;
    regions.push_back({address, bytes, pointer}); return address;
  }
  void* mapped(u32 address, u32 bytes) {
    for (const auto& r : regions) {
      if (address >= r.address && (u64)address + bytes <= (u64)r.address + r.bytes) {
        return (u8*)r.pointer + address - r.address;
      }
    }
    return nullptr;
  }
  int call(u32 syscall, u32 a, u32 b, u32 c) {
    RequestInput input{}; prepares = 0;
    Status status = file_request(syscall, a, b, c, input, layout);
    if (status != Status::Ok) { return (int)status; }
    if (layout == RequestLayout::Legacy) { return S_NOTSUPPORTED; }
    last = execute_request(input, adapter);
    int result = file_result(input.kind, last); assert(!acquired); drain(); return result;
  }
  static Status prepare(void* p, UserRegion region, UserAccess access, void*& out) {
    auto& h = *static_cast<Harness*>(p); assert(!h.acquired); ++h.prepares;
    if (h.fail_prepare == h.prepares) { return Status::NoMemory; }
    assert(access == UserAccess::Read || access == UserAccess::Write || access == UserAccess::ReadWrite);
    out = h.mapped(region.address, region.bytes); return out ? Status::Ok : Status::Invalid;
  }
  static Status copy_path(void* p, u32 address, char* out, u32 cap, u32& length) {
    auto& h = *static_cast<Harness*>(p); assert(!h.acquired); ++h.prepares;
    if (h.fail_prepare == h.prepares) { return Status::NoMemory; }
    for (u32 i = 0; i < cap; ++i) {
      auto* byte = static_cast<const char*>(h.mapped(address + i, 1));
      if (!byte) { return Status::Invalid; }
      out[i] = *byte; if (!out[i]) { length = i; return Status::Ok; }
    }
    return Status::NameTooLong;
  }
  static Status decode(void*, const RequestInput& input, const void* bytes, RequestSpec& out) { return decode_file_request(input, bytes, out); }
  static void encode(void*, RequestKind kind, const RequestOutcome& result, void* out, u32 bytes) { encode_file_result(kind, result, out, bytes); }
  static Status acquire(void* p, u32 handle, RequestBinding& out) {
    auto& h = *static_cast<Harness*>(p);
    for (auto& slot : h.slots) {
      if (slot.visible && slot.handle == handle) {
        Status status = open_file_binding(*slot.payload, slot.rights, &slot, out);
        if (status == Status::Ok) { ++slot.leases; ++h.acquired; } return status;
      }
    }
    return Status::BadHandle;
  }
  static void drop(void* p, RequestBinding& out) {
    auto& h = *static_cast<Harness*>(p); auto& slot = *static_cast<Slot*>(out.lease);
    assert(h.acquired && slot.leases); --h.acquired; --slot.leases; out = {};
  }
  static Status reserve(void* p, BindingKind kind, u32 rights, ReservedOpen& out) {
    auto& h = *static_cast<Harness*>(p);
    for (auto& slot : h.slots) {
      if (slot.payload) { continue; }
      OpenCleanup cleanup; OK(allocate_open_file(kind, rights, cleanup, {}, slot.payload));
      slot.handle = h.next_handle++; slot.rights = rights; slot.cursor = 0;
      Status status = open_file_reservation(*slot.payload, slot.handle, out); out.token = &slot; return status;
    }
    return Status::Limit;
  }
  static void cancel(void*, ReservedOpen& reservation) {
    auto& slot = *static_cast<Slot*>(reservation.token); assert(!slot.visible); close_open_file(slot.payload); reservation = {};
  }
  static void publish(void*, ReservedOpen& reservation) {
    auto& slot = *static_cast<Slot*>(reservation.token); assert(publish_open_file(*slot.payload)); slot.visible = true; reservation = {};
  }
  static Status iterate(void* p, u64 directory, u64 cookie, BackendEntry& out, DirectoryStep& step, DirectoryScanBudget& budget) {
    auto& s = *static_cast<Script*>(p); ++s.iterations;
    for (u32 i = (u32)cookie; i < s.entries.size(); ++i) {
      if (!budget.take()) { out.next_cookie = cookie; step = DirectoryStep::Yield; return Status::Ok; }
      const auto& entry = s.entries[i];
      if (!entry.used || entry.parent != directory) { continue; }
      out = {}; out.object_key = entry.key; out.next_cookie = i + 1; out.kind = s.inode(entry.key).attrs.kind;
      out.name_length = (u32)entry.name.size(); assert(out.name_length <= NameMax);
      std::memcpy(out.name, entry.name.data(), out.name_length); step = DirectoryStep::Entry; return Status::Ok;
    }
    if (!budget.take()) { out.next_cookie = cookie; step = DirectoryStep::Yield; return Status::Ok; }
    step = DirectoryStep::End; return Status::Ok;
  }
  void drain() {
    mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{};
    for (u32 round = 0; ; ++round) {
      assert(round < 100); budget.begin(stats); budget.turn(); bool pending = false;
      for (auto& slot : slots) {
        if (slot.payload && slot.payload->phase() == OpenPhase::Closing) {
          pending |= !release_open_file_step(slot.payload, slot.cursor, budget, slot.error);
        }
      }
      if (!pending) { break; }
    }
  }
  void close(int handle) {
    for (auto& slot : slots) {
      if (slot.visible && slot.handle == (u32)handle) { assert(!slot.leases); slot.visible = false; close_open_file(slot.payload); drain(); return; }
    }
    assert(false);
  }
  int open(const std::string& path, u32 rights = FS_READ | FS_WRITE, u32 flags = 0) {
    int handle = client.open(1, path.c_str(), rights, flags); assert(handle > 0); return handle;
  }
  FileStatV2 metadata(int handle) { FileStatV2 result{}; STATUS(client.stat(handle, &result), S_OK); return result; }
  int mount_extra(bool readonly) {
    assert(!extra); extra = new Backend(readonly); script().add(1, "mnt", NodeKind::Directory);
    PathRef point; OK(resolve(ResolveMode::KernelAbsolute, nullptr, {"/mnt", 4}, point));
    OK(attach_mount(extra->mount, point)); release(point);
    return open("mnt", FS_RIGHTS, OPEN_DIRECTORY);
  }
};
static void versions() {
  const struct { RequestKind kind; u32 old_size, new_size; } cases[] = {
    {RequestKind::Read, sizeof(FileIo), sizeof(FileIoV2)}, {RequestKind::Write, sizeof(FileIo), sizeof(FileIoV2)},
    {RequestKind::Stat, sizeof(FileStat), sizeof(FileStatV2)}, {RequestKind::DirectoryRead, sizeof(DirPage), sizeof(DirPageV2)},
    {RequestKind::Stage, sizeof(StageSpec), sizeof(StageSpecV2)}, {RequestKind::Publish, sizeof(CommitInfo), sizeof(CommitInfoV2)},
    {RequestKind::Commit, sizeof(CommitInfo), sizeof(CommitInfoV2)}};
  for (const auto& test : cases) {
    RequestLayout layout; OK(request_layout(test.kind, test.old_size, layout)); assert(layout == RequestLayout::Legacy);
    RequestSpec out;
    // Poison pointer: selection/rejection must not even read the short header.
    EXPECT(decode_file_request({test.kind, 1, {1, test.old_size}, {}}, (const void*)1, out), Status::NotSupported);
    OK(request_layout(test.kind, test.new_size, layout)); assert(layout == RequestLayout::V2);
    EXPECT(request_layout(test.kind, test.new_size - 1, layout), Status::Invalid);
  }
  Harness h; h.script().add(1, "file", NodeKind::Regular, "hello"); int file = h.open("file");
  for (u32 syscall : {SYS_FILE_READ_AT, SYS_FILE_WRITE_AT, SYS_FILE_STAT, SYS_DIR_READ, SYS_FILE_STAGE, SYS_FILE_PUBLISH, SYS_FILE_COMMIT}) {
    u32 bytes = syscall == SYS_FILE_STAT || syscall == SYS_FILE_PUBLISH || syscall == SYS_FILE_COMMIT ? 56 : syscall == SYS_DIR_READ ? 40 : 32;
    for (u32 bad = 0; bad < 3; ++bad) {
      alignas(8) u8 header[56]{}; u32 size = bytes, version = FILE_V2_VERSION;
      if (bad == 0) { version = 99; } if (bad == 1) { --size; }
      std::memcpy(header, &size, 4); std::memcpy(header + 4, &version, 4);
      if (bad == 2 && syscall == SYS_FILE_STAT) { continue; } // No reserved input field.
      if (bad == 2) { header[bytes - 4] = 1; if (syscall == SYS_DIR_READ) { header[bytes - 4] = 0; header[28] = 1; } }
      u32 before = h.calls(); STATUS(h.call(syscall, (u32)file, h.address(header, bytes), bytes), S_INVALID); assert(h.calls() == before);
    }
  }
  FileStatV2 output{}; STATUS(h.client.stat(file, &output), S_OK); assert(output.length == 5 && output.allocated_bytes == 4096);
  auto before = output; STATUS(h.client.stat(99999, &output), S_BADHANDLE); assert(std::memcmp(&before, &output, sizeof(output)) == 0);
  h.fail_prepare = 1; u32 calls = h.calls(); STATUS(h.client.stat(file, &output), S_NOMEM);
  assert(h.calls() == calls && h.last.retry == RetryPoint::UserPreparation && std::memcmp(&before, &output, sizeof(output)) == 0); h.fail_prepare = 0;
  // Metadata codecs preserve the shared directory wire format and old requests
  // are selected before preparation; no fake v1 support in the new core.
  STATUS(h.call(SYS_DIR_READ, 1, 1, sizeof(DirPage)), S_NOTSUPPORTED); assert(!h.prepares);
  u8 data[64]{}; DirPageV2 page{sizeof(page), 2, h.address(data, sizeof(data)), sizeof(data)};
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_NOTSUPPORTED); // Backend lacks optional iterate.
  h.base.backend.ops.iterate = Harness::iterate; u32 stats = h.script().stats, loads = h.script().loads;
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_OK);
  assert(page.done && page.count == 1 && page.used == 32 && h.script().stats == stats && h.script().loads == loads);
  sino::directory_v2::EntryView entry{}; STATUS(sino::directory_v2::entry(data, page.used, entry), S_OK);
  assert(entry.name_bytes == 4 && std::memcmp(entry.name, "file", 4) == 0);
  h.base.backend.ops.iterate = [](void* p, u64, u64, BackendEntry&, DirectoryStep&, DirectoryScanBudget&) {
    ++static_cast<Script*>(p)->iterations; return Status::Again;
  };
  page.cursor = 0; u32 iterations = h.script().iterations;
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_AGAIN); assert(h.script().iterations == iterations + 3);
  page.capacity = FILE_V2_IO_MAX + 1; calls = h.calls();
  STATUS(h.client.directory(1, page, data, sizeof(data)), S_LIMIT); assert(h.calls() == calls);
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
  h.script().read_error = Status::Io; STATUS(h.client.read(file, offset, buffer, 1), S_IO); assert(h.last.retry == RetryPoint::None);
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
  h.script().commit_error = Status::Ok; h.base.backend.ops.commit = [](void*, u64, u64) { return CommitResult{Status::Ok, 0}; };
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
  assert(h.script().publications == published && h.last.retry == RetryPoint::UserPreparation && std::memcmp(&before, &info, sizeof(info)) == 0); h.fail_prepare = 0;
  STATUS(h.client.publish(absent, &info), S_OK); STATUS(h.client.commit(absent, &info), S_OK);
}
int main() {
  versions(); assert(!allocations); std::puts("PASS vfs.sdk.versions");
  names(); assert(!allocations); std::puts("PASS vfs.sdk.names");
  ranges(); assert(!allocations); std::puts("PASS vfs.sdk.ranges");
  identity(); assert(!allocations); std::puts("PASS vfs.sdk.identity");
  stage_token(); assert(!allocations); std::puts("PASS vfs.sdk.stage-token");
}
