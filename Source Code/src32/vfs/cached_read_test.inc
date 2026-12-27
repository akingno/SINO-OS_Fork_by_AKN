// ShellBridge: real node locks, cache pages and kernel-thread handoff.
// The backend yields only inside read_at, where device waits normally occur.
namespace {
struct ReadTest {
  u32 calls[4], fail, shortAt, closedAt;
  bool pause, entered, other, completed, overlap;
  bool faulted, missing, partial;
  u8 version;
  NodeRef* file;
  IoResult result;
  task::WaitQueue wait;
  u8* data;
};
ReadTest* activeRead;
Status testStat(void*, u64 key, BackendStat& stat) {
  stat = {};
  stat.kind = key == 1 ? NodeKind::Directory : NodeKind::Regular;
  stat.size = 2 * PAGE_SIZE + 13;
  return Status::Ok;
}
u8 expected(u64 key, u64 at) {
  return at / PAGE_SIZE == 1 ? 0 : (u8)(at + key);
}
IoResult testRead(void* context, u64 key, u64 offset, void* out, u32 size) {
  auto& t = *static_cast<ReadTest*>(context);
  u32 n = ++t.calls[key];
  if (t.pause && key == 2 && n == 1) {
    t.entered = true;
    t.wait.notifyAll();
    t.wait.wait(t.wait.epoch(), ticks + 50);
    t.overlap = t.other;
  }
  if (key == 3) { t.other = true; }
  if (n == t.closedAt) { return {Status::Closed, 0}; }
  if (n == t.fail) { return {Status::Io, 0}; }
  if (n == t.shortAt) { size /= 2; }
  for (u32 i = 0; i < size; ++i) { static_cast<u8*>(out)[i] = expected(key, offset + i); }
  if (!offset && size && t.version) { static_cast<u8*>(out)[0] = t.version; }
  return {n == t.shortAt ? Status::Io : Status::Ok, size};
}
void firstReader() {
  ReadTest& t = *activeRead;
  t.result = read_at(*t.file, 0, t.data, PAGE_SIZE);
  t.completed = true;
  t.wait.notifyAll();
}
#define READ_CHECK(expr) do { if (!(expr)) { return __LINE__; } } while (false)
u32 runReadTest(ReadTest& t, NodeRef& file, NodeRef& peer, u32 id) {
  u8* buf = t.data + PAGE_SIZE;
  auto read = [&](u64 at, u32 size) { return read_at(file, at, buf, size); };
  if (id == 2) {
    t.pause = true;
    t.file = &file;
    activeRead = &t;
    if (task::startKernel(firstReader) < 0) { activeRead = nullptr; return __LINE__; }
    while (!t.entered && !t.completed) { t.wait.wait(t.wait.epoch(), ticks + 50); }
    auto other = read_at(peer, 0, buf, PAGE_SIZE);
    auto second = read(0, PAGE_SIZE);
    while (!t.completed) { t.wait.wait(t.wait.epoch(), ticks + 50); }
    activeRead = nullptr;
    READ_CHECK(other.status == Status::Ok && other.bytes == PAGE_SIZE && t.overlap);
    READ_CHECK(t.result.status == Status::Ok && t.result.bytes == PAGE_SIZE);
    READ_CHECK(second.status == Status::Ok && second.bytes == PAGE_SIZE && t.calls[2] == 1);
    for (u32 i = 0; i < PAGE_SIZE; ++i) { READ_CHECK(t.data[i] == expected(2, i) && t.data[i] == buf[i]); }
  } else if (id == 3) {
    for (u32 i = 0; i < 8; ++i) {
      auto r = read(i * 512, 512);
      READ_CHECK(r.status == Status::Ok && r.bytes == 512);
      for (u32 j = 0; j < 512; ++j) { READ_CHECK(buf[j] == expected(2, i * 512 + j)); }
    }
    READ_CHECK(mm::cache::stats().high.protectedPages == 0);
    READ_CHECK(read(512, 512).bytes == 512 && mm::cache::stats().high.protectedPages == 1);
    READ_CHECK(t.calls[2] == 2); // original 512 and one tail fill
    for (u32 i = 0; i < 2; ++i) {
      auto r = read(PAGE_SIZE - 7, PAGE_SIZE + 64);
      READ_CHECK(r.status == Status::Ok && r.bytes == PAGE_SIZE + 20);
      for (u32 j = 0; j < r.bytes; ++j) { READ_CHECK(buf[j] == expected(2, PAGE_SIZE - 7 + j)); }
      READ_CHECK(t.calls[2] == 3 && !read(2 * PAGE_SIZE + 13, 1).bytes);
    }
  } else {
    t.fail = 2;
    auto r = read(12, 40);
    READ_CHECK(r.status == Status::Ok && r.bytes == 40 && buf[39] == expected(2, 51) && t.calls[2] == 2);
    t.shortAt = 3;
    r = read(12, 40);
    READ_CHECK(r.status == Status::Io && r.bytes == 20 && t.calls[2] == 3);
    t.closedAt = 4;
    r = read(12, 40);
    READ_CHECK(r.status == Status::Closed && !r.bytes && t.calls[2] == 4);
    t.fail = 7;
    r = read(12, 40);
    READ_CHECK(r.status == Status::Ok && r.bytes == 40 && t.calls[2] == 7);
    READ_CHECK(read(0, PAGE_SIZE).bytes == PAGE_SIZE && t.calls[2] == 8);
    t.fail = 9;
    r = read(PAGE_SIZE - 5, 16);
    READ_CHECK(r.status == Status::Io && r.bytes == 5 && t.calls[2] == 9);
  }
  return 0;
}
#undef READ_CHECK
}

u32 test_immutable(u32 id) {
  ReadTest t{};
  BackendOps ops{};
  ops.root = [](void*, u64& key) { key = 1; return Status::Ok; };
  ops.lookup = [](void*, u64, Name n, u64& key) { key = n.bytes[0] == 'a' ? 2 : 3; return Status::Ok; };
  ops.load = ops.stat = testStat;
  ops.forget = [](void*, u64, ReclaimSink&) {};
  ops.read_at = testRead;
  MountRef mount;
  NodeRef dir, file, peer;
  t.data = static_cast<u8*>(kmalloc(3 * PAGE_SIZE));
  if (!t.data) { return __LINE__; }
  u32 result = __LINE__;
  if (register_backend(ops, &t, true, mount, false, read_cached) == Status::Ok &&
      root(mount, dir) == Status::Ok && lookup(dir, {"a", 1}, file) == Status::Ok &&
      lookup(dir, {"b", 1}, peer) == Status::Ok) {
    result = runReadTest(t, file, peer, id);
  }
  release(peer); release(file); release(dir);
  if (mount.valid() && unregister_backend(mount) != Status::Ok) { panic("test mount retained", id, 0); }
  kfree(t.data);
  return result;
}
