#include "../sector-fixture.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>
#include "../../../src32/fs/block_device.h"
#include "../../../src32/disk.h"
using namespace fs::block;
static void expect(Status actual, Status expected, int line) {
  if (actual != expected) {
    std::fprintf(stderr, "line %d: actual=%d expected=%d\n", line, (int)actual, (int)expected); std::abort();
  }
}
#define EXPECT(call, status) expect((call), (status), __LINE__)
#define OK(call) EXPECT((call), Status::Ok)
static void io(IoResult result, Status status, u32 bytes, int line) {
  expect(result.status, status, line);
  if (result.bytes != bytes) { std::fprintf(stderr, "line %d: bytes=%u expected=%u\n", line, result.bytes, bytes); std::abort(); }
}
#define IO(call, status, bytes) io((call), (status), (bytes), __LINE__)
enum class Operation : u32 { Read, Write, Flush };
struct Call { Operation kind; u64 lba; };
static u8 pattern(u64 lba, u32 byte) { return (u8)(lba * 17u + byte * 7u); }
struct Script {
  u64 sectors = 4096;
  std::vector<Call> calls;
  std::map<u64, std::vector<u8>> contents;
  u32 reads = 0, writes = 0, flushes = 0, fail_read = 0, fail_write = 0;
  Status read_error = Status::Timeout, write_error = Status::NoSpace, flush_error = Status::Ok;
  bool mutate_failed_write = false;
  static Status read(void* p, u64 lba, u8* data) {
    auto& s = *static_cast<Script*>(p); assert(lba < s.sectors);
    s.calls.push_back({Operation::Read, lba}); ++s.reads;
    if (s.fail_read == s.reads) { return s.read_error; }
    const auto found = s.contents.find(lba);
    for (u32 i = 0; i < ata::SectorBytes; ++i) {
      data[i] = found == s.contents.end() ? pattern(lba, i) : found->second[i];
    }
    return Status::Ok;
  }
  static Status write(void* p, u64 lba, const u8* data) {
    auto& s = *static_cast<Script*>(p); assert(lba < s.sectors);
    s.calls.push_back({Operation::Write, lba}); ++s.writes;
    bool failed = s.fail_write == s.writes;
    if (!failed || s.mutate_failed_write) { s.contents[lba] = std::vector<u8>(data, data + ata::SectorBytes); }
    return failed ? s.write_error : Status::Ok;
  }
  static Status flush(void* p) {
    auto& s = *static_cast<Script*>(p); s.calls.push_back({Operation::Flush, 0}); ++s.flushes; return s.flush_error;
  }
  Device device(bool readonly = false) { return {17, sectors, ata::SectorBytes, readonly, this, fs::block::test_ops<read, write, flush>()}; }
  void reset_calls() { calls.clear(); reads = writes = flushes = 0; fail_read = fail_write = 0; }
};
// The production ata_device adapter is linked unchanged; only port I/O is stubbed.
extern "C" void* kmalloc(u32 n) { return std::malloc(n); }
extern "C" void kfree(void* p) { std::free(p); }
Disk disks[4];
static std::vector<Call> ata_calls;
static int selected_slot = -1;
static bool ata_success = true;
u32 disk_read(int slot, u64 lba, u32, u8* data) {
  assert(slot >= 0 && slot < 4 && disks[slot].present && lba < disks[slot].sectors);
  selected_slot = slot; ata_calls.push_back({Operation::Read, lba});
  if (!ata_success) { return 0; }
  for (u32 i = 0; i < ata::SectorBytes; ++i) { data[i] = pattern(lba, i); } return 1;
}
u32 disk_write(int slot, u64 lba, u32, const u8*) {
  assert(slot >= 0 && slot < 4 && disks[slot].present && lba < disks[slot].sectors);
  selected_slot = slot; ata_calls.push_back({Operation::Write, lba}); return ata_success ? 1 : 0;
}
int disk_flush(int slot) {
  assert(slot >= 0 && slot < 4 && disks[slot].present);
  selected_slot = slot; ata_calls.push_back({Operation::Flush, 0}); return ata_success ? 1 : 0;
}
static Volume volume(Script& script, u64 start, u64 count, bool readonly = false) {
  Volume result; OK(Volume::create(script.device(), start, count, readonly, VolumePurpose::Filesystem, result)); return result;
}
static void geometry() {
  Script script; Volume view = volume(script, 37, 11);
  assert(view.valid() && view.device_identity() == 17 && view.start_sector() == 37 && view.sector_count() == 11);
  assert(view.sector_bytes() == 512 && view.capacity_bytes() == 5632 && !view.readonly());
  assert(view.purpose() == VolumePurpose::Filesystem && script.calls.empty());
  u8 data[1536]; std::memset(data, 0xcc, sizeof(data));
  IO(view.read(0, data, 1), Status::Ok, 1); assert(data[0] == pattern(37, 0) && data[1] == 0xcc);
  assert(script.calls.size() == 1 && script.calls[0].lba == 37);
  script.reset_calls();
  IO(view.read(511, data, 3), Status::Ok, 3);
  assert(script.calls.size() == 2 && script.calls[0].lba == 37 && script.calls[1].lba == 38);
  assert(data[0] == pattern(37, 511) && data[1] == pattern(38, 0) && data[2] == pattern(38, 1));
  script.reset_calls(); IO(view.read(view.capacity_bytes() - 1, data, 1), Status::Ok, 1);
  assert(data[0] == pattern(47, 511) && script.calls.size() == 1 && script.calls[0].lba == 47);
  script.reset_calls(); IO(view.read(view.capacity_bytes() - 512, data, 512), Status::Ok, 512);
  assert(script.calls.size() == 1 && script.calls[0].lba == 47 && data[511] == pattern(47, 511));
  script.reset_calls();
  IO(view.read(view.capacity_bytes(), nullptr, 0), Status::Ok, 0);
  IO(view.write(view.capacity_bytes(), nullptr, 0), Status::Ok, 0);
  IO(view.read(1, nullptr, 0), Status::Ok, 0); // Empty requests need no alignment or buffer.
  IO(view.read(view.capacity_bytes() + 1, nullptr, 0), Status::Invalid, 0);
  IO(view.read(view.capacity_bytes() - 1, data, 2), Status::Invalid, 0);
  IO(view.write(view.capacity_bytes() - 512, data, 1024), Status::Invalid, 0);
  IO(view.read(~0ull, data, 2), Status::FileTooLarge, 0);
  IO(view.read(0, nullptr, 1), Status::Invalid, 0);
  IO(view.write(0, nullptr, 512), Status::Invalid, 0);
  assert(script.calls.empty());
  for (u32 i = 0; i < sizeof(data); ++i) { data[i] = (u8)(i * 3); }
  IO(view.write(0, data, 1024), Status::Ok, 1024);
  assert(script.calls.size() == 2 && script.calls[0].lba == 37 && script.calls[1].lba == 38 && !script.reads && !script.flushes);
  assert(script.contents.size() == 2 && script.contents[37][511] == data[511] && script.contents[38][511] == data[1023]);
  IO(view.read(0, data + 1024, 512), Status::Ok, 512); assert(std::memcmp(data, data + 1024, 512) == 0);
  OK(view.flush()); assert(script.flushes == 1);
  script.reset_calls();
  EXPECT(Volume::create(script.device(), 4095, 2, false, VolumePurpose::Filesystem, view), Status::Invalid);
  EXPECT(Volume::create(script.device(), 0, 0, false, VolumePurpose::Filesystem, view), Status::Invalid);
  EXPECT(Volume::create(script.device(), ~0ull - 1, 3, false, VolumePurpose::Filesystem, view), Status::FileTooLarge);
  EXPECT(Volume::create(script.device(), 0, ~0ull / 512 + 1, false, VolumePurpose::Filesystem, view), Status::FileTooLarge);
  EXPECT(Volume::create(script.device(), 0, 1, false, (VolumePurpose)99, view), Status::Invalid);
  assert(view.start_sector() == 37 && view.sector_count() == 11 && script.calls.empty());
  Volume empty; IO(empty.read(0, nullptr, 0), Status::Invalid, 0); EXPECT(empty.flush(), Status::Invalid);
}
static void capability() {
  Script script; Volume view = volume(script, 7, 400);
  std::vector<u8> buffer(MaxTransferBytes + 512, 0xa5);
  IO(view.read(0, buffer.data(), MaxTransferBytes + 1), Status::Limit, 0);
  IO(view.write(0, buffer.data(), MaxTransferBytes + 512), Status::Limit, 0);
  IO(view.write(1, buffer.data(), 512), Status::Invalid, 0);
  IO(view.write(0, buffer.data(), 513), Status::Invalid, 0); assert(script.calls.empty());
  IO(view.read(1, buffer.data(), MaxTransferBytes), Status::Ok, MaxTransferBytes);
  assert(script.reads == MaxReadSectors && script.calls.front().lba == 7 && script.calls.back().lba == 135);
  assert(buffer.front() == pattern(7, 1) && buffer[MaxTransferBytes - 1] == pattern(135, 0));
  script.reset_calls(); IO(view.write(512, buffer.data(), MaxTransferBytes), Status::Ok, MaxTransferBytes);
  assert(script.writes == MaxWriteSectors && script.calls.front().lba == 8 && script.calls.back().lba == 135 && !script.reads && !script.flushes);
  script.reset_calls(); script.sectors = 1ull << 40;
  OK(Volume::create(script.device(), ata::Lba28Sectors - 1, 1, false, VolumePurpose::Fixture, view));
  IO(view.read(511, buffer.data(), 1), Status::Ok, 1);
  assert(script.calls.back().lba == 0x0fffffffu && view.purpose() == VolumePurpose::Fixture);
  script.reset_calls();
  OK(Volume::create(script.device(), ata::Lba28Sectors - 1, 2, false, VolumePurpose::Filesystem, view));
  IO(view.read(0, buffer.data(), 1024), Status::Ok, 1024);
  assert(script.calls.back().lba == ata::Lba28Sectors);
  script.reset_calls();
  OK(Volume::create(script.device(), 0, ata::Lba28Sectors, false, VolumePurpose::Filesystem, view));
  assert(view.capacity_bytes() == 0x2000000000ull);
  IO(view.read(0x100000000ull + 13, buffer.data(), 5), Status::Ok, 5);
  assert(script.calls.back().lba == 0x800000 && buffer[0] == pattern(0x800000, 13));
  script.reset_calls();
  Device device = script.device(); device.sector_bytes = 4096;
  EXPECT(Volume::create(device, 0, 1, false, VolumePurpose::Filesystem, view), Status::NotSupported);
  device.sector_bytes = 0; EXPECT(Volume::create(device, 0, 1, false, VolumePurpose::Filesystem, view), Status::NotSupported);
  device = script.device(); device.identity = 0;
  EXPECT(Volume::create(device, 0, 1, false, VolumePurpose::Filesystem, view), Status::Invalid);
  device = script.device(); device.sectors = 1000;
  EXPECT(Volume::create(device, 999, 2, false, VolumePurpose::Filesystem, view), Status::Invalid);
  OK(Volume::create(device, 999, 1, false, VolumePurpose::Filesystem, view)); assert(script.calls.empty());
  // The same validated descriptor is used by the real ATA adapter; capacity is
  // addressable sectors, not a promise of LBA48 or of a persistent UUID.
  disks[2].present = 1; disks[2].sectors = 0xffffffffu;
  Device native; OK(ata_device(2, native)); assert(native.identity == 3 && native.sectors == 0xffffffffu);
  EXPECT(ata_device(4, native), Status::Invalid); EXPECT(ata_device(1, native), Status::NotFound);
  assert(native.identity == 3 && ata_calls.empty());
  OK(Volume::create(native, ata::Lba28Sectors - 1, 1, false, VolumePurpose::Fixture, view));
  IO(view.read(0, buffer.data(), 512), Status::Ok, 512);
  assert(selected_slot == 2 && ata_calls.back().lba == ata::Lba28Sectors - 1); ata_calls.clear();
}
static void errors() {
  Script script; Volume view = volume(script, 17, 64); u8 buffer[1536]{};
  script.fail_read = 2;
  IO(view.read(511, buffer, 1025), Status::Timeout, 1); assert(script.reads == 2 && buffer[0] == pattern(17, 511) && !buffer[1]);
  script.reset_calls(); script.fail_read = 3; script.read_error = Status::Corrupt;
  IO(view.read(0, buffer, sizeof(buffer)), Status::Corrupt, 1024); assert(script.reads == 3);
  for (Status status : {Status::Io, Status::Again, Status::NotSupported}) {
    script.reset_calls(); script.fail_read = 1; script.read_error = status;
    IO(view.read(0, buffer, 512), status, 0); assert(script.reads == 1);
  }
  script.reset_calls(); script.fail_write = 2; script.mutate_failed_write = true;
  IO(view.write(0, buffer, sizeof(buffer)), Status::NoSpace, 512);
  assert(script.writes == 2 && !script.reads && !script.flushes && script.contents.size() == 2);
  // The failed sector may already have changed. Only its confirmed prefix is
  // returned, and the layer neither retries nor flushes implicitly.
  script.reset_calls(); script.fail_write = 1; script.write_error = Status::Io;
  IO(view.write(0, buffer, 512), Status::Io, 0); assert(script.writes == 1 && !script.flushes);
  script.flush_error = Status::Timeout; EXPECT(view.flush(), Status::Timeout); assert(script.flushes == 1);
  script.reset_calls(); Volume readonly = volume(script, 17, 64, true);
  IO(readonly.write(0, buffer, 512), Status::ReadOnly, 0); EXPECT(readonly.flush(), Status::ReadOnly);
  IO(readonly.write(readonly.capacity_bytes(), nullptr, 0), Status::Ok, 0); assert(script.calls.empty());
  Device device = script.device(true);
  OK(Volume::create(device, 17, 64, false, VolumePurpose::Filesystem, readonly)); assert(readonly.readonly());
  IO(readonly.write(0, buffer, 512), Status::ReadOnly, 0); assert(script.calls.empty());
  device = script.device(); device.ops = {};
  OK(Volume::create(device, 0, 1, false, VolumePurpose::Filesystem, view));
  IO(view.read(0, buffer, 1), Status::NotSupported, 0);
  IO(view.write(0, buffer, 512), Status::NotSupported, 0); EXPECT(view.flush(), Status::NotSupported);
  IO(view.read(0, nullptr, 0), Status::Ok, 0); assert(script.calls.empty());
  Device native; OK(ata_device(2, native));
  OK(Volume::create(native, 9, 16, true, VolumePurpose::Fixture, readonly));
  IO(readonly.write(0, buffer, 512), Status::ReadOnly, 0); EXPECT(readonly.flush(), Status::ReadOnly); assert(ata_calls.empty());
  OK(Volume::create(native, 9, 16, false, VolumePurpose::Fixture, view)); ata_success = false;
  IO(view.read(0, buffer, 512), Status::Io, 0); IO(view.write(0, buffer, 512), Status::Io, 0);
  EXPECT(view.flush(), Status::Io); assert(ata_calls.size() == 3 && selected_slot == 2);
  ata_success = true;
}
int main() {
  geometry(); std::puts("PASS vfs.block.geometry");
  capability(); std::puts("PASS vfs.block.capability");
  errors(); std::puts("PASS vfs.block.errors");

  using ata::Address;
  constexpr u64 edge = ata::Lba28Sectors, large = 1ull << 30;
  u16 words[256]{};
  bool ext, unsupported;
  words[59] = 0x110; // a previous mode cannot replace capability
  for (u16 invalid : {0, 0xffff, 0x801, 0x8001, 0x8003, 0x80ff}) {
    words[47] = invalid;
    assert(ata::read_group(words) == 0);
  }
  for (u16 cap : {2,4,8,16,32,64,128}) {
    words[47] = 0x8000 | cap;
    assert(ata::read_group(words) == (cap > 16 ? 16 : cap));
  }
  assert(ata::read_command(false, 0) == 0x20 && ata::read_command(true, 0) == 0x24);
  assert(ata::read_command(false, 16) == 0xc4 && ata::read_command(true, 16) == 0x29);
  words[60] = 123;
  assert(ata::identify(words, ext, unsupported) == 123 && !ext && !unsupported);
  assert(ata::address(large, ext, edge, 1) == Address::Invalid);
  words[83] = 0x4400; words[101] = 0x4000;
  assert(ata::identify(words, ext, unsupported) == large && ext);
  assert(ata::address(large, ext, edge-2, 2) == Address::Legacy);
  assert(ata::address(large, ext, edge-1, 2) == Address::Extended);
  assert(ata::address(large, false, edge-1, 2) == Address::Invalid);
  std::puts("PASS vfs.block.address");

  u8 data[1024]{};
  Device dev; Volume view;
  disks[0].present = 1; disks[0].sectors = (1ull << 32) + 77;
  OK(ata_device(0, dev));
  OK(Volume::create(dev, dev.sectors-1, 1, false, VolumePurpose::Filesystem, view));
  ata_calls.clear();
  IO(view.write(0, data, 1024), Status::Invalid, 0);
  IO(view.read(511, data, 2), Status::Invalid, 0);
  assert(ata_calls.empty() && ata::address(dev.sectors, true, dev.sectors-1, 2) == Address::Invalid);
  assert(ata::address(~0ull, true, ata::Lba48Sectors, 1) == Address::Invalid);
  IO(view.write(0, data, 512), Status::Ok, 512);
  assert(ata_calls.back().lba == dev.sectors-1);
  std::puts("PASS vfs.block.wide");

  words[106] = 0x6003; // 512e
  assert(ata::identify(words, ext, unsupported) == large && !unsupported);
  words[106] = 0x5000; words[117] = 2048;
  assert(!ata::identify(words, ext, disks[1].unsupported_sector));
  EXPECT(ata_device(1, dev), Status::UnsupportedSector);
  dev = {1, 2, 2048, true, nullptr, {}};
  EXPECT(Volume::create(dev, 0, 2, true, VolumePurpose::Filesystem, view), Status::NotSupported);
  std::puts("PASS vfs.block.logical");
}
