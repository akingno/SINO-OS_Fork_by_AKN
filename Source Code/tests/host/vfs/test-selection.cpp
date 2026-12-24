#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
#include "../../../src32/vfs/volume.h"
#include "../../../src32/disk.h"
using namespace vfs;
namespace vol = vfs::volume;
using vol::Volume; using vol::VolumePurpose;
static void expect(Status actual, Status expected, int line) {
  if (actual != expected) { std::fprintf(stderr, "line %d: actual=%d expected=%d\n", line, (int)actual, (int)expected); std::abort(); }
}
#define EXPECT(call, status) expect((call), (status), __LINE__)
#define OK(call) EXPECT(call, Status::Ok)
Disk disks[4];
struct Medium { std::map<u32, std::vector<u8>> sectors; u32 reads = 0, writes = 0, flushes = 0; bool fail = false; };
static Medium media[4];
static u8* sector(u32 slot, u32 lba) {
  auto& bytes = media[slot].sectors[lba]; if (bytes.empty()) { bytes.resize(512); } return bytes.data();
}
int disk_read(int slot, u32 lba, u8* data) {
  assert(slot >= 0 && slot < 4 && disks[slot].present && lba < disks[slot].sectors);
  auto& medium = media[slot]; ++medium.reads; if (medium.fail) { return 0; }
  auto found = medium.sectors.find(lba);
  if (found == medium.sectors.end()) { std::memset(data, 0, 512); } else { std::memcpy(data, found->second.data(), 512); } return 1;
}
int disk_write(int slot, u32 lba, const u8* data) { ++media[slot].writes; std::memcpy(sector(slot, lba), data, 512); return 1; }
int disk_flush(int slot) { ++media[slot].flushes; return 1; }
static void reset() {
  std::memset(disks, 0, sizeof(disks)); for (auto& medium : media) { medium = {}; }
}
static void disk(u32 slot, u32 sectors = 32768) { disks[slot].present = 1; disks[slot].sectors = sectors; }
static void put32(u8* bytes, u32 value) { for (u32 i = 0; i < 4; ++i) { bytes[i] = (u8)(value >> (8 * i)); } }
static void partition(u32 slot, u32 index, u32 start, u32 count, u8 type = 0x83) {
  u8* bytes = sector(slot, 0); bytes[510] = 0x55; bytes[511] = 0xaa;
  u8* entry = bytes + 446 + index * 16; entry[4] = type; put32(entry + 8, start); put32(entry + 12, count);
}
static void no_writes() { for (const auto& medium : media) { assert(!medium.writes && !medium.flushes); } }
static vol::Uuid uuid(u8 byte) { vol::Uuid result; result.bytes[0] = byte; return result; }
static Volume view(u32 slot, u64 start, u64 count, VolumePurpose purpose = VolumePurpose::Filesystem, bool readonly = true) {
  vol::Device device; OK(fs::block::ata_device(slot, device)); Volume result;
  OK(Volume::create(device, start, count, readonly, purpose, result)); return result;
}
struct Probes {
  struct Reply { u64 device, start; Status status; vol::ProbeInfo info; };
  std::vector<Reply> replies; u32 calls = 0;
  static Status inspect(void* p, const Volume& view, vol::ProbeInfo& info) {
    auto& script = *static_cast<Probes*>(p); ++script.calls; assert(view.readonly());
    u8 bytes[512]{}; assert(view.write(0, bytes, sizeof(bytes)).status == Status::ReadOnly);
    assert(view.flush() == Status::ReadOnly);
    for (const auto& reply : script.replies) {
      if (reply.device == view.device_identity() && reply.start == view.start_sector()) { info = reply.info; return reply.status; }
    }
    return Status::NotFound;
  }
  void valid(u32 slot, u64 start, u8 id, u64 bytes = 4096, bool has_uuid = true) {
    replies.push_back({slot + 1ull, start, Status::Ok, {vol::FilesystemKind::Ext2, has_uuid, uuid(id), bytes}});
  }
  vol::Probe probe() { return {this, inspect}; }
};
static void explicit_geometry() {
  reset(); disk(1, 65536); partition(1, 0, 2048, 12000);
  vol::Device device; OK(fs::block::ata_device(1, device)); vol::Layout layout;
  OK(vol::discover(device, false, layout)); assert(layout.kind == vol::LayoutKind::Mbr && layout.count == 1);
  assert(layout.partitions[0].start == 2048 && layout.partitions[0].sectors == 12000);
  vol::Policy policy; vol::Claims claims; vol::Selected selected; Probes probes; probes.valid(1, 2048, 7);
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected));
  assert(selected.view.device_identity() == 2 && selected.view.start_sector() == 2048 && selected.view.sector_count() == 12000);
  OK(claims.release(selected.claim));
  // Same executable, different slot/capacity/partition geometry. No compiled-in
  // length or IDE coordinate participates in the filesystem identity policy.
  reset(); disk(3, 100000);
  partition(3, 0, 24096, 4000); partition(3, 2, 28096, 4000); partition(3, 3, 4096, 20000);
  probes = {}; probes.valid(3, 4096, 7); selected = {};
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected));
  assert(selected.view.device_identity() == 4 && selected.view.start_sector() == 4096 && probes.calls == 3);
  OK(claims.release(selected.claim)); selected = {};
  OK(fs::block::ata_device(3, device));
  partition(3, 2, 28095, 4000);
  EXPECT(vol::discover(device, true, layout), Status::Corrupt);
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Corrupt);
  assert(!selected.claim && !selected.view.valid() && probes.calls == 3);
  std::memset(sector(3, 0), 0, 512); partition(3, 0, 99000, 2000); EXPECT(vol::discover(device, true, layout), Status::Corrupt);
  std::memset(sector(3, 0), 0, 512); partition(3, 0, 2048, 2000); sector(3, 0)[511] = 0;
  EXPECT(vol::discover(device, true, layout), Status::Corrupt);
  for (u8 type : {0xee, 5, 0x0f, 0x85}) {
    std::memset(sector(3, 0), 0, 512); partition(3, 0, 2048, 2000, type);
    EXPECT(vol::discover(device, true, layout), Status::NotSupported);
  }
  std::memset(sector(3, 0), 0, 512); std::memcpy(sector(3, 1), "EFI PART", 8);
  EXPECT(vol::discover(device, true, layout), Status::NotSupported); std::memset(sector(3, 1), 0, 512);
  EXPECT(vol::discover(device, false, layout), Status::NotSupported);
  OK(vol::discover(device, true, layout)); assert(layout.kind == vol::LayoutKind::Raw && layout.partitions[0].sectors == 100000);
  selected = {}; probes.replies.clear(); policy.allow_raw = true;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::NotFound);
  assert(!selected.view.valid() && !selected.claim); no_writes();
}
static void overlap() {
  reset(); disk(0, 50000); disk(1); vol::Claims claims;
  auto legacy = view(0, 2048, 20000, VolumePurpose::LegacySnapshot, false);
  u64 token = 0; OK(claims.acquire(legacy, token)); u64 other = 0;
  EXPECT(claims.acquire(view(0, 2048, 20000), other), Status::Busy);
  EXPECT(claims.acquire(legacy, other), Status::Busy);
  EXPECT(claims.acquire(view(0, 1000, 2000, VolumePurpose::Fixture), other), Status::Busy);
  auto adjacent = view(0, 22048, 1000); OK(claims.acquire(adjacent, other));
  sector(0, 2048)[0] = 1; sector(0, 22048)[0] = 2; u8 bytes[512];
  assert(legacy.read(0, bytes, 512).status == Status::Ok && bytes[0] == 1);
  assert(adjacent.read(0, bytes, 512).status == Status::Ok && bytes[0] == 2);
  auto remote = view(1, 2048, 20000, VolumePurpose::Fixture, false); u64 third = 0; OK(claims.acquire(remote, third));
  u64 stale = token; OK(claims.release(token)); OK(claims.acquire(legacy, token)); assert(token != stale);
  EXPECT(claims.release(stale), Status::NotFound); EXPECT(claims.check(legacy), Status::Busy);
  OK(claims.release(token)); OK(claims.release(other)); OK(claims.release(third));
  // Shared readonly aliases of one purpose are safe; a later writer is not.
  u64 aliases[vol::ClaimLimit]{};
  for (auto& alias : aliases) { OK(claims.acquire(adjacent, alias)); }
  EXPECT(claims.acquire(adjacent, token), Status::Limit);
  EXPECT(claims.check(view(0, 22048, 1000, VolumePurpose::Filesystem, false)), Status::Busy);
  for (auto& alias : aliases) { OK(claims.release(alias)); }
  // Runtime selection skips a claimed legacy interval and never probes it.
  reset(); disk(0); disk(1); auto all_legacy = view(0, 0, 32768, VolumePurpose::LegacySnapshot, false);
  OK(claims.acquire(all_legacy, token)); partition(1, 0, 2048, 16000);
  Probes probes; probes.valid(1, 2048, 1); vol::Policy policy;
  vol::Selected selected; OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected));
  assert(selected.skipped == 1 && selected.skip_reason[0] == Status::Busy);
  assert(probes.calls == 1 && selected.view.device_identity() == 2); OK(claims.release(selected.claim)); OK(claims.release(token)); no_writes();
}
static void no_format() {
  reset(); disk(1); sector(1, 2)[56] = 0x53; sector(1, 2)[57] = 0xef;
  vol::Claims claims; Volume legacy; u64 token = 0;
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotFound); assert(!media[1].reads && !token);
  disk(0); sector(0, 2)[56] = 0x53; sector(0, 2)[57] = 0xef;
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotSupported); assert(!token && !legacy.valid());
  std::memcpy(sector(0, 0), "SINODSK1", 8);
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotSupported); assert(!token);
  std::memset(sector(0, 2), 0, 512); std::memset(sector(0, 0), 0, 512); partition(0, 0, 2048, 20000, 0x83);
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotSupported);
  sector(0, 0)[511] = 0; EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::Corrupt);
  std::memset(sector(0, 0), 0, 512); sector(0, 0)[0] = 0x42;
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotSupported);
  std::memset(sector(0, 0), 0, 512); media[0].fail = true;
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::Io); media[0].fail = false;
  OK(vol::legacy_snapshot(claims, legacy, token)); assert(legacy.purpose() == VolumePurpose::LegacySnapshot && token);
  EXPECT(claims.check(view(0, 0, 32768)), Status::Busy); OK(claims.release(token));
  partition(0, 0, 2048, 20000, 0x7f); OK(vol::legacy_snapshot(claims, legacy, token));
  assert(legacy.start_sector() == 2048 && legacy.sector_count() == 20000); OK(claims.release(token));
  sector(0, 2050)[56] = 0x53; sector(0, 2050)[57] = 0xef;
  EXPECT(vol::legacy_snapshot(claims, legacy, token), Status::NotSupported); no_writes();
}
static void selection_diagnostics() {
  reset(); disk(0); disk(3); partition(3, 0, 2048, 12000);
  Probes probes; probes.valid(3, 2048, 1);
  vol::Claims claims;
  vol::Policy by_uuid{vol::SelectionMode::MatchUuid, uuid(1)};
  vol::Policy unique;
  auto check = [&](Status reason, Status unique_status) {
    vol::Selected selected;
    OK(vol::select(vol::ata_inventory(), probes.probe(), by_uuid, claims, selected));
    assert(selected.view.device_identity() == 4 && selected.skipped == 1 && selected.skip_reason[0] == reason);
    assert(selected.skip_reason[3] == Status::Ok);
    OK(claims.release(selected.claim)); selected = {};
    EXPECT(vol::select(vol::ata_inventory(), probes.probe(), unique, claims, selected), unique_status);
    if (unique_status == Status::Ok) {
      assert(selected.view.device_identity() == 4 && selected.skipped == 1 && selected.skip_reason[0] == reason);
      OK(claims.release(selected.claim));
    } else {
      assert(!selected.view.valid() && !selected.claim && !selected.skipped);
    }
  };
  check(Status::NotSupported, Status::Ok); // Bare disk, disallowed by policy.
  std::memcpy(sector(0, 1), "EFI PART", 8);
  check(Status::NotSupported, Status::Ok);
  std::memset(sector(0, 1), 0, 512); partition(0, 0, 2048, 12000, 0x0f);
  check(Status::NotSupported, Status::Ok);
  sector(0, 0)[511] = 0;
  check(Status::Corrupt, Status::Corrupt);
  media[0].fail = true;
  check(Status::Io, Status::Io);

  // Preserve the best diagnostic on failure without publishing a claim or output.
  disk(1); std::memcpy(sector(1, 1), "EFI PART", 8);
  by_uuid.expected = uuid(2);
  vol::Selected selected;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), by_uuid, claims, selected), Status::Io);
  assert(!selected.view.valid() && !selected.claim && !selected.skipped && selected.skip_reason[0] == Status::Ok);
  disks[0].present = 0;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), by_uuid, claims, selected), Status::NotSupported);
  disks[1].present = 0; disks[0].present = 1; media[0].fail = false;

  // The same error from a recognized filesystem is distinct from an unsupported partition layout.
  partition(0, 0, 2048, 12000);
  probes.valid(0, 2048, 2); probes.replies.back().status = Status::NotSupported;
  by_uuid.expected = uuid(1);
  check(Status::NotSupported, Status::NotSupported);
  probes.replies.back().status = Status::Ok; probes.replies.back().info.format_bytes = 513;
  check(Status::Corrupt, Status::Corrupt);
  probes.replies.back().status = Status::NoMemory;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), by_uuid, claims, selected), Status::NoMemory);

  probes.replies.back().status = Status::Ok; probes.replies.back().info.format_bytes = 4096;
  disk(1); std::memset(sector(1, 1), 0, 512);
  partition(1, 0, 2048, 12000); probes.valid(1, 2048, 2);
  OK(vol::select(vol::ata_inventory(), probes.probe(), by_uuid, claims, selected));
  assert(selected.view.device_identity() == 4 && !selected.skipped);
  OK(claims.release(selected.claim)); selected = {};
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), unique, claims, selected), Status::Exists);
  auto inventory = vol::ata_inventory();
  inventory.get = [](void*, u32 slot, vol::Device& out) { return fs::block::ata_device(slot == 2 ? 0 : slot, out); };
  EXPECT(vol::select(inventory, probes.probe(), by_uuid, claims, selected), Status::Corrupt);
  assert(!selected.view.valid() && !selected.claim && !selected.skipped);
  no_writes();

  // A damaged volume outranks an unsupported one, whatever the slot or partition order.
  reset(); disk(0); disk(1); disk(3); std::memcpy(sector(0, 1), "EFI PART", 8);
  partition(1, 0, 2048, 4000); partition(1, 1, 6048, 4000); partition(3, 0, 2048, 12000);
  Probes ranked; ranked.valid(3, 2048, 1);
  ranked.replies.push_back({2, 2048, Status::NotSupported, {}}); ranked.replies.push_back({2, 6048, Status::Io, {}});
  by_uuid.expected = uuid(1); selected = {};
  OK(vol::select(vol::ata_inventory(), ranked.probe(), by_uuid, claims, selected));
  assert(selected.skipped == 3 && selected.skip_reason[0] == Status::NotSupported && selected.skip_reason[1] == Status::Io);
  OK(claims.release(selected.claim)); selected = {}; by_uuid.expected = uuid(2);
  EXPECT(vol::select(vol::ata_inventory(), ranked.probe(), by_uuid, claims, selected), Status::Io);
  assert(!selected.view.valid() && !selected.claim && !selected.skipped); no_writes();
  // Busy on either side of a stronger error must not hide that diagnostic.
  for(Status reason:{Status::NotSupported,Status::Corrupt,Status::Io}) {
    reset();disk(0);disk(3);partition(0,0,2048,4000);partition(0,1,6048,4000);partition(0,2,10048,4000);partition(3,0,2048,12000);
    u64 first=0,last=0;OK(claims.acquire(view(0,2048,4000,VolumePurpose::Fixture,false),first));OK(claims.acquire(view(0,10048,4000,VolumePurpose::Fixture,false),last));
    Probes mixed;mixed.valid(3,2048,1);mixed.replies.push_back({1,6048,reason,{}});by_uuid.expected=uuid(1);selected={};
    OK(vol::select(vol::ata_inventory(),mixed.probe(),by_uuid,claims,selected));assert(selected.skipped==1&&selected.skip_reason[0]==reason);
    OK(claims.release(selected.claim));OK(claims.release(first));OK(claims.release(last));
  }
}
static void identity() {
  reset(); disk(1); Probes probes; probes.valid(1, 0, 0, 4096, false);
  vol::Claims claims; vol::Policy policy; policy.allow_raw = true; vol::Selected selected;
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected)); assert(!selected.filesystem.has_uuid);
  OK(claims.release(selected.claim)); selected = {};
  policy.mode = vol::SelectionMode::MatchUuid; policy.expected = uuid(1);
  // Even nonzero UUID bytes cannot grant identity when the validity flag is false.
  probes.replies[0].info.uuid = uuid(1);
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::NotFound);
  probes.replies[0].info.has_uuid = true;
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected)); OK(claims.release(selected.claim)); selected = {};
  disk(3); probes.valid(3, 0, 2);
  policy.mode = vol::SelectionMode::UniqueValidFilesystem;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Exists); assert(!selected.claim);
  policy.mode = vol::SelectionMode::MatchUuid;
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected)); assert(selected.view.device_identity() == 2);
  OK(claims.release(selected.claim)); selected = {}; probes.replies[1].info.uuid = uuid(1);
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Exists);
  probes.replies[1].info.uuid = uuid(2); policy.expected = uuid(3);
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::NotFound);
  policy.expected = {}; u32 before = probes.calls;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Invalid); assert(probes.calls == before);
  policy.mode = vol::SelectionMode::UniqueValidFilesystem; disks[3].present = 0;
  probes.replies[0].info.uuid = {};
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Corrupt);
  probes.replies[0].info.uuid = uuid(1); probes.replies[0].info.format_bytes = 32768ull * 512 + 512;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Corrupt);
  probes.replies[0].info.format_bytes = 0x100000200ull; disks[1].sectors = 0x1000000;
  OK(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected)); assert(selected.filesystem.format_bytes > 0xffffffffull);
  OK(claims.release(selected.claim)); selected = {}; probes.replies[0].status = Status::Corrupt;
  EXPECT(vol::select(vol::ata_inventory(), probes.probe(), policy, claims, selected), Status::Corrupt);
  EXPECT(vol::select(vol::ata_inventory(), {nullptr, nullptr}, policy, claims, selected), Status::NotSupported); no_writes();
  selection_diagnostics();
}
int main() {
  explicit_geometry(); std::puts("PASS vfs.selection.explicit");
  overlap(); std::puts("PASS vfs.selection.overlap");
  no_format(); std::puts("PASS vfs.selection.no-format");
  identity(); std::puts("PASS vfs.selection.identity");
}
