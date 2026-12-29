#include "ext2.h"
#include "volume_label.h"
#include "write.h"
#ifdef PAVONIS_SHELL_BRIDGE
#include "../../disk.h"
#endif
#include "../../mm/kmalloc.h"

extern "C" { volatile u32 ext2_temporary_buffers = 0, ext2_inode_pins = 0; }
#ifdef PAVONIS_SHELL_BRIDGE
extern "C" { u32 system_read_counts[4], data_read_counts[4]; }
#endif
namespace fs::ext2 {
bool power(u32 n, u32 base) { while (n > 1 && n % base == 0) { n /= base; } return n == 1; }
bool backup_group(const Filesystem& f, u32 g) {
  return !(f.ro_compat & 1) || g == 0 || g == 1 || power(g, 3) || power(g, 5) || power(g, 7);
}
namespace {
u16 le16(const u8* p) { return (u16)(p[0] | (u16)p[1] << 8); }
u32 le32(const u8* p) { return p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24; }
Status exact(const block::Volume& v, u64 offset, void* p, u32 n) {
  IoResult r = v.read(offset, p, n);
  return r.status != Status::Ok ? r.status : r.bytes == n ? Status::Ok : Status::Io;
}
struct Buffer {
  u8* data = nullptr;
  Buffer() = default;
  explicit Buffer(u32 bytes) { allocate(bytes); }
  bool allocate(u32 bytes) {
    if (!data) { data = static_cast<u8*>(kmalloc(bytes)); if (data) { ++ext2_temporary_buffers; } }
    return data != nullptr;
  }
  ~Buffer() { if (data) { kfree(data); --ext2_temporary_buffers; } }
  Buffer(const Buffer&) = delete;
  Buffer& operator=(const Buffer&) = delete;
};
u32 block_shift(const Filesystem& f) { return f.block_size == 1024 ? 10 : f.block_size == 2048 ? 11 : 12; }
bool label_is(const u8* field, const char* expected) {
  for (u32 i = 0; i < 16; ++i) {
    if (field[i] != (u8)*expected) return false;
    if (*expected) ++expected;
  }
  return true;
}
Status super(const block::Volume& v, Filesystem& f, u32& reserved, BootVolumes* boot) {
  if (v.capacity_bytes() < 2048) { return Status::NotFound; }
  Buffer buffer(1024); if (!buffer.data) { return Status::NoMemory; }
  u8* b = buffer.data;
  Status s = exact(v, 1024, b, 1024); if (s != Status::Ok) { return s; }
  if (le16(b + 56) != 0xef53) { return Status::NotFound; }
  if (boot) {
    volume::Uuid id;
    for (u32 i = 0; i < 16; ++i) id.bytes[i] = b[104 + i];
    if (!volume::valid_uuid(boot->system)) {
      if (!v.readonly() || !label_is(b + 120, "PAVO-SYSTEM") || !volume::valid_uuid(id))
        return Status::Corrupt;
    } else {
      if (volume::equal_uuid(id, boot->system) || label_is(b + 120, "PAVO-SYSTEM"))
        return Status::NotFound;
      if (!pavonis_data_label(b + 120)) {
        boot->other_label = true;
        return Status::NotFound;
      }
    }
  }
  f.revision = le32(b + 76); f.creator = le32(b + 72);
  if (f.revision > 1 || f.creator != 0) { return Status::NotSupported; }
  f.compat = le32(b + 92); f.incompat = le32(b + 96); f.ro_compat = le32(b + 100);
  if (!f.revision && (f.compat || f.incompat || f.ro_compat)) { return Status::Corrupt; }
  // Deliberately enumerated ext2 layout. Other feature semantics need review.
  if ((f.incompat & ~2u) || (f.compat & ~0x38u) || (f.ro_compat & ~7u)) { return Status::NotSupported; }
  u32 log = le32(b + 24);
  if (log > 2 || le32(b + 28) != log) { return Status::NotSupported; }
  f.block_size = 1024u << log;
  f.blocks = le32(b + 4); f.inodes = le32(b); f.first = le32(b + 20);
  f.per_group = le32(b + 32); f.inodes_per_group = le32(b + 40);
  f.inode_size = f.revision ? le16(b + 88) : 128;
  f.first_inode = f.revision ? le32(b + 84) : 11;
  f.state = le16(b + 58); reserved = (f.compat & 0x10) ? le16(b + 206) : 0;
  if (f.first != (log ? 0u : 1u) || f.blocks <= f.first || !f.inodes ||
      !f.per_group || f.per_group > f.block_size * 8 || le32(b + 36) != f.per_group ||
      !f.inodes_per_group || f.inodes_per_group > f.block_size * 8 ||
      f.inode_size < 128 || f.inode_size > f.block_size || (f.inode_size & (f.inode_size - 1)) ||
      f.inodes_per_group % (f.block_size / f.inode_size) ||
      (u64)f.blocks * f.block_size > v.capacity_bytes() ||
      le32(b + 12) > f.blocks || le32(b + 16) > f.inodes || le32(b + 8) > f.blocks ||
      (f.revision && (le32(b + 84) < 11 || le32(b + 84) > f.inodes))) { return Status::Corrupt; }
  f.group_count = (f.blocks - f.first - 1) / f.per_group + 1;
  if ((f.inodes - 1) / f.inodes_per_group + 1 != f.group_count) { return Status::Corrupt; }
  if (f.revision) { for (u32 i = 0; i < 16; ++i) { f.uuid.bytes[i] = b[104 + i]; } }
  f.volume = v; return Status::Ok;
}
bool data_block(const Filesystem& f, u32 block) {
  if (block < f.first || block >= f.blocks) { return false; }
  const Group& g = f.groups[(block - f.first) / f.per_group];
  u32 table_blocks = (f.inodes_per_group * f.inode_size) >> block_shift(f);
  return block >= g.reserved_end && block != g.bitmap && block != g.inode_bitmap &&
         !(block >= g.table && block - g.table < table_blocks);
}
struct Inode { BackendStat stat{}; u32 pointers[15]{}; };
Status inode(Filesystem& f, u64 key, Inode& out) {
  if ((key != 2 && key < f.first_inode) || key > f.inodes) { return Status::Corrupt; }
  u8 b[128];
#ifdef PAVONIS_SHELL_BRIDGE
  if (!f.writer) { ++system_read_counts[0]; }
#endif
  Status s = write::copy_inode(f, key, b, sizeof(b));
  if (s != Status::Ok) { return s; }
  u32 mode = le16(b), type = mode & 0xf000, flags = le32(b + 32);
  if ((!le16(b + 26) && !write::held_unlinked(f, key)) || le32(b + 20)) { return Status::Corrupt; }
  // These flags change block interpretation (compression, extents, inline data).
  if (flags & (0x200u | 0x800u | 0x80000u | 0x10000000u)) { return Status::NotSupported; }
  auto& a = out.stat;
  a.kind = type == 0x8000 ? NodeKind::Regular : type == 0x4000 ? NodeKind::Directory :
           type == 0xa000 ? NodeKind::Symlink : NodeKind::Other;
  if (type != 0x8000 && type != 0x4000 && type != 0xa000 && type != 0x1000 &&
      type != 0x2000 && type != 0x6000 && type != 0xc000) { return Status::Corrupt; }
  a.size = le32(b + 4);
  if (type == 0x8000) {
    u32 high = le32(b + 108);
    if (high && !(f.ro_compat & 2)) { return Status::Corrupt; }
    a.size |= (u64)high << 32;
    if (a.size > 0x7fffffffull && !(f.ro_compat & 2)) { return Status::Corrupt; }
  }
  u64 n = f.block_size / 4;
  if ((type == 0x8000 || type == 0x4000) && a.size > (12 + n + n*n + n*n*n) * f.block_size) { return Status::Corrupt; }
  if (type == 0x4000 && (!a.size || (a.size & (f.block_size - 1)))) { return Status::Corrupt; }
  a.mode = mode & 07777; a.uid = le16(b + 2) | (u32)le16(b + 120) << 16;
  a.gid = le16(b + 24) | (u32)le16(b + 122) << 16; a.links = le16(b + 26);
  a.access_time = le32(b + 8); a.change_time = le32(b + 12); a.modify_time = le32(b + 16);
  a.allocated_bytes = (u64)le32(b + 28) * 512;
  u32 acl = le32(b + 104);
  if (acl && (!(f.compat & 8) || !data_block(f, acl))) { return Status::Corrupt; }
  if (le32(b + 112)) { return Status::NotSupported; } // fragment addressing
  for (u32 i = 0; i < 15; ++i) { out.pointers[i] = le32(b + 40 + i * 4); }
  return Status::Ok;
}
// Each operation owns its scratch blocks, retaining indirect blocks only for
// that operation. Concurrent reads never share a mutable cursor or buffer.
struct Reader {
  Filesystem& f;
  Buffer indirect[3];
  u32 cached[3]{};
  explicit Reader(Filesystem& fs) : f(fs) {}
  // Lookahead must not allocate or issue metadata I/O ahead of pending data.
  Status map(const Inode& in, u64 logical, u32& result, bool cachedOnly = false) {
    u64 n = f.block_size / 4; u32 level = 0, block;
    if (logical < 12) { block = in.pointers[logical]; }
    else {
      logical -= 12; u64 span = n;
      for (level = 1; level <= 3; ++level) {
        if (logical < span) { break; } logical -= span; span *= n;
      }
      if (level > 3) { return Status::FileTooLarge; }
      block = in.pointers[11 + level];
      for (u32 depth = 0; depth < level && block; ++depth) {
        if (!data_block(f, block)) { return Status::Corrupt; }
        if (cachedOnly && cached[depth] != block) { return Status::Again; }
        if (!indirect[depth].allocate(f.block_size)) { return Status::NoMemory; }
        u8* p = indirect[depth].data;
        if (cached[depth] != block) {
          cached[depth] = 0;
          Status s = exact(f.volume, (u64)block * f.block_size, p, f.block_size);
          if (s != Status::Ok) { return s; } cached[depth] = block;
        }
        span >>= block_shift(f) - 2;
        u32 index = (u32)(logical >> ((block_shift(f) - 2) * (level - depth - 1))); logical &= span - 1;
        block = le32(p + index * 4);
      }
    }
    if (block && !data_block(f, block)) { return Status::Corrupt; }
    result = block; return Status::Ok;
  }
};
Status root_cb(void* c, u64& key) { key = 2; return write::guard(*static_cast<Filesystem*>(c)); }
Status stat_cb(void* context, u64 key, BackendStat& out) {
  Inode in; Status s = inode(*static_cast<Filesystem*>(context), key, in);
  if (s == Status::Ok) { out = in.stat; } return s;
}
Status load_cb(void* context, u64 key, BackendStat& out) {
  Status s = stat_cb(context, key, out);
  if (s == Status::Ok) { s = write::pin(*static_cast<Filesystem*>(context), key); }
  if (s == Status::Ok) { ++ext2_inode_pins; } return s;
}
void forget_cb(void* c, u64 key, ReclaimSink& sink) {
  auto& f = *static_cast<Filesystem*>(c); if (f.writer) { write::unpin(f, key, sink); } --ext2_inode_pins;
}
IoResult read_cb(void* context, u64 key, u64 offset, void* buffer, u32 bytes) {
  auto& f = *static_cast<Filesystem*>(context);
  if (bytes > IoMax || (bytes && !buffer)) { return {Status::Invalid, 0}; }
  Inode in; Status s = inode(f, key, in); if (s != Status::Ok) { return {s, 0}; }
  if (in.stat.kind != NodeKind::Regular) { return {in.stat.kind == NodeKind::Directory ? Status::IsDirectory : Status::NotSupported, 0}; }
  if (!bytes || offset >= in.stat.size) { return {Status::Ok, 0}; }
  if (bytes > in.stat.size - offset) { bytes = (u32)(in.stat.size - offset); }
  Reader reader(f);
  auto* dst = static_cast<u8*>(buffer); u32 done = 0;
  while (done < bytes) {
    u32 block = 0, within = (u32)(offset & (f.block_size - 1)), count = f.block_size - within;
    if (count > bytes - done) { count = bytes - done; }
    s = reader.map(in, offset >> block_shift(f), block); if (s != Status::Ok) { return {s, done}; }
    if (block) {
      // Extend only through already mapped, physically adjacent blocks.
      // bytes was clipped to IoMax and EOF. done advances only on transfer.
      u32 last = block;
      while (count < bytes - done) {
        u32 next = 0;
        s = reader.map(in, (offset + count) >> block_shift(f), next, true);
        if (s != Status::Ok || !next || next != last + 1) break;
        last = next;
        const u32 left = bytes - done - count;
        count += left < f.block_size ? left : f.block_size;
      }
#ifdef PAVONIS_SHELL_BRIDGE
      u32* counts = f.writer ? data_read_counts : system_read_counts;
      counts[1] += last - block + 1; counts[2] += count; ++counts[3];
      if (f.writer) {
        counts[0] = f.block_size;
        const u64 id = f.volume.device_identity();
        if (id && id <= 4) {
          auto& stats = disk_reads[id - 1];
          ++stats.content;
          ++stats.lengths[count == 1024 ? 0 : count == 4096 ? 1 : count == 65536 ? 2 : 3];
        }
      }
#endif
      IoResult r = f.volume.read((u64)block * f.block_size + within, dst + done, count);
      done += r.bytes;
      if (r.status != Status::Ok || r.bytes != count) { return {r.status == Status::Ok ? Status::Io : r.status, done}; }
      // Again defers a new index block to the next iteration. A bad mapping
      // follows the confirmed run, never superseding an earlier read error.
      if (s != Status::Ok && s != Status::Again) return {s, done};
    } else { for (u32 i = 0; i < count; ++i) { dst[done + i] = 0; } done += count; }
    offset += count;
  }
  // An unrelated writer can fault the volume while this thread waits for
  // disk I/O. Keep confirmed bytes but do not publish a successful fill.
  return {write::guard(f), done};
}
NodeKind kind(u32 type) {
  return type == 1 ? NodeKind::Regular : type == 2 ? NodeKind::Directory :
         type == 7 ? NodeKind::Symlink : type == 0 ? NodeKind::Unknown : NodeKind::Other;
}
Status walk(Filesystem& f, u64 key, u64 cookie, DirectorySink* sink, const Name* wanted, u64& found) {
  Inode in; Status s = inode(f, key, in); if (s != Status::Ok) { return s; }
  if (in.stat.kind != NodeKind::Directory) { return Status::NotDirectory; }
  if (cookie > in.stat.size) { return Status::Again; }
  Reader reader(f); Buffer directory(f.block_size);
  if (!directory.data) { return Status::NoMemory; }
  u8* b = directory.data;
  u64 base = cookie & ~(u64)(f.block_size - 1);
  for (; base < in.stat.size; base += f.block_size) {
    if (sink && !sink->scan(f.block_size)) { return Status::Ok; }
    u32 block = 0; s = reader.map(in, base >> block_shift(f), block);
    if (s != Status::Ok) { return s; } if (!block) { return Status::Corrupt; }
    s = exact(f.volume, (u64)block * f.block_size, b, f.block_size); if (s != Status::Ok) { return s; }
    for (u32 pos = 0; pos < f.block_size;) {
      if (f.block_size - pos < 8) { return Status::Corrupt; }
      u32 ino = le32(b + pos), rec = le16(b + pos + 4);
      u32 length = f.incompat & 2 ? b[pos + 6] : le16(b + pos + 6);
      u32 type = f.incompat & 2 ? b[pos + 7] : 0;
      if (rec < 12 || (rec & 3) || rec > f.block_size - pos || length > 255 ||
          length > rec - 8 || ino > f.inodes || type > 7 || (ino && !length)) { return Status::Corrupt; }
      for (u32 i = 0; ino && i < length; ++i) { if (!b[pos + 8 + i] || b[pos + 8 + i] == '/') { return Status::Corrupt; } }
      u64 next = base + pos + rec;
      if (base + pos < cookie && next > cookie) { return Status::Again; }
      if (base + pos >= cookie) {
        if (wanted && ino && length == wanted->length) {
          bool match = true;
          for (u32 i = 0; i < length; ++i) { if (b[pos + 8 + i] != (u8)wanted->bytes[i]) { match = false; break; } }
          if (match) { found = ino; return Status::Ok; }
        }
        bool dot = length == 1 && b[pos + 8] == '.';
        bool dotdot = length == 2 && b[pos + 8] == '.' && b[pos + 9] == '.';
        if (sink && !(ino && !dot && !dotdot ? sink->emit(ino, next, kind(type), {reinterpret_cast<char*>(b + pos + 8), length}) : sink->skip(next))) { return Status::Ok; }
      }
      pos += rec;
    }
  }
  if (sink) { sink->end(); return Status::Ok; } return Status::NotFound;
}
Status lookup_cb(void* c, u64 key, Name name, u64& out) {
  return walk(*static_cast<Filesystem*>(c), key, 0, nullptr, &name, out);
}
Status iterate_cb(void* c, u64 key, u64 cookie, DirectorySink& sink) {
  u64 ignored = 0; return walk(*static_cast<Filesystem*>(c), key, cookie, &sink, nullptr, ignored);
}
Status parent_cb(void* c, u64 key, u64& out) {
  Status s = lookup_cb(c, key, {"..", 2}, out);
  if (s != Status::Ok) { return s == Status::NotFound ? Status::Corrupt : s; }
  BackendStat stat{}; s = stat_cb(c, out, stat);
  return s != Status::Ok ? s : stat.kind == NodeKind::Directory && (key != 2 || out == 2) ? Status::Ok : Status::Corrupt;
}
}
Status open(const block::Volume& v, Filesystem& f, BootVolumes* boot) {
  if (f.groups || !v.valid()) { return Status::Invalid; }
  u32 reserved = 0; Status s = super(v, f, reserved, boot); if (s != Status::Ok) { return s; }
  u32 descriptors = (u32)(((u64)f.group_count * 32 + f.block_size - 1) >> block_shift(f));
  u32 table_blocks = (f.inodes_per_group * f.inode_size) >> block_shift(f);
  u32 first_group = f.blocks - f.first;
  if (first_group > f.per_group) { first_group = f.per_group; }
  // Reject self-contradictory geometry before allocating a descriptor array:
  // the first group must hold SB/GDT/reserved GDT, two bitmaps and inode table.
  if (1ull + descriptors + reserved + 2 + table_blocks > first_group) { return Status::Corrupt; }
  if (f.group_count > (~0u / sizeof(Group))) { return Status::Limit; }
  f.groups = static_cast<Group*>(kzalloc(f.group_count * sizeof(Group)));
  if (!f.groups) { return Status::NoMemory; }
  Buffer descriptors_buffer(f.block_size);
  if (!descriptors_buffer.data) { close(f); return Status::NoMemory; }
  for (u32 i = 0; i < f.group_count; ++i) {
    u32 within = (i * 32) & (f.block_size - 1);
    if (!within) {
      s = exact(v, (u64)(f.first + 1) * f.block_size + (u64)i * 32, descriptors_buffer.data, f.block_size);
      if (s != Status::Ok) { break; }
    }
    const u8* b = descriptors_buffer.data + within;
    Group& g = f.groups[i]; u64 start = f.first + (u64)i * f.per_group;
    u64 end = start + f.per_group; if (end > f.blocks) { end = f.blocks; }
    u64 reserved_end = start + (backup_group(f, i) ? 1ull + descriptors + reserved : 0);
    g.bitmap = le32(b); g.inode_bitmap = le32(b + 4); g.table = le32(b + 8);
    if (reserved_end > end || g.bitmap < reserved_end || g.bitmap >= end ||
        g.inode_bitmap < reserved_end || g.inode_bitmap >= end || g.bitmap == g.inode_bitmap ||
        g.table < reserved_end || g.table >= end || table_blocks > end - g.table ||
        (g.bitmap >= g.table && g.bitmap - g.table < table_blocks) ||
        (g.inode_bitmap >= g.table && g.inode_bitmap - g.table < table_blocks) ||
        le16(b + 12) > end - start || le16(b + 14) > f.inodes_per_group || le16(b + 16) > f.inodes_per_group) { s = Status::Corrupt; break; }
    g.reserved_end = (u32)reserved_end;
  }
  if (s == Status::Ok) {
    Inode root; s = inode(f, 2, root);
    if (s == Status::Ok && root.stat.kind != NodeKind::Directory) { s = Status::Corrupt; }
    u64 parent = 0; if (s == Status::Ok) { s = parent_cb(&f, 2, parent); }
  }
  if (s == Status::Ok && !v.readonly()) { s = write::start(f); }
  if (s != Status::Ok) { close(f); } return s;
}
void close(Filesystem& f) { write::stop(f); kfree(f.groups); f.groups = nullptr; }
Status inspect(void* context, const block::Volume& v, volume::ProbeInfo& info) {
  Filesystem f; u32 reserved = 0; Status s = super(v, f, reserved, static_cast<BootVolumes*>(context)); if (s != Status::Ok) { return s; }
  info = {volume::FilesystemKind::Ext2, f.revision != 0 && volume::valid_uuid(f.uuid), f.uuid, (u64)f.blocks * f.block_size};
  close(f); return Status::Ok;
}
const BackendOps& operations() {
  static const BackendOps ops = {root_cb, load_cb, forget_cb, stat_cb, lookup_cb, iterate_cb, read_cb,
    write::create, write::remove, write::rename, write::data, write::truncate, write::stage, write::publish, write::volume_commit, parent_cb};
  return ops;
}
}
