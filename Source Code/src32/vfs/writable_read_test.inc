// ShellBridge only. The real-volume probes exclusively create their own file.
namespace {
#define CACHE_CHECK(expr) do { if (!(expr)) { return __LINE__; } } while (false)
bool transferred(IoResult r, u32 size) { return r.status == Status::Ok && r.bytes == size; }
constexpr u32 samplePages = 4;
struct ReadSample { u32 commands, blocks, bytes, hits, bypasses, checksum, runs; };
ReadSample samples[3];
u32 scanFile(NodeRef& file, u8* buf, ReadSample& sample) {
  for (u32 page = 0; page < samplePages; ++page) {
    CACHE_CHECK(transferred(read_at(file, page * PAGE_SIZE, buf, PAGE_SIZE), PAGE_SIZE));
    for (u32 i = 0; i < PAGE_SIZE; ++i) {
      CACHE_CHECK(buf[i] == (u8)(i + page));
      sample.checksum = sample.checksum * 31 + buf[i];
    }
  }
  return 0;
}
ReadSample snapshot() {
  u32 commands = 0;
  for (const auto& drive : disk_reads) commands += drive.commands;
  return {commands, data_read_counts[1], data_read_counts[2],
          mm::cache::stats().hits, mm::cache::bypasses, 0, data_read_counts[3]};
}
u32 repeatFile(ParentPath& path, NodeRef& a, NodeRef& b, u8* buf) {
  for (u32 page = 0; page < samplePages; ++page) {
    for (u32 i = 0; i < PAGE_SIZE; ++i) { buf[i] = (u8)(i + page); }
    CACHE_CHECK(transferred(write_at(a, page * PAGE_SIZE, buf, PAGE_SIZE), PAGE_SIZE));
  }
  for (u32 i = 0; i < 3; ++i) {
    if (i == 2) { release(a); release(b); }
    auto& sample = samples[i];
    sample = snapshot();
    if (i == 2) { CACHE_CHECK(lookup(path.parent.node, path.name(), b) == Status::Ok); }
    u32 error = scanFile(b, buf, sample);
    if (error) { return error; }
    auto end = snapshot();
    sample.commands = end.commands - sample.commands;
    sample.blocks = end.blocks - sample.blocks;
    sample.runs = end.runs - sample.runs;
    sample.bytes = end.bytes - sample.bytes;
    sample.hits = end.hits - sample.hits;
    sample.bypasses = end.bypasses - sample.bypasses;
  }
  CACHE_CHECK(lookup(path.parent.node, path.name(), a) == Status::Ok);
  CACHE_CHECK(transferred(write_at(a, PAGE_SIZE-1, "xy", 2), 2));
  CACHE_CHECK(transferred(read_at(b, PAGE_SIZE-1, buf, 2), 2) && buf[0]=='x' && buf[1]=='y');
  CACHE_CHECK(transferred(append(b, "z", 1), 1));
  CACHE_CHECK(transferred(read_at(a, samplePages*PAGE_SIZE, buf, 2), 1) && buf[0]=='z');
  return 0;
}
u32 replaceFile(ParentPath& path, NodeRef& a, NodeRef& b, u8* buf, Stage& replacement) {
  NodeStat old{};
  CACHE_CHECK(stat(a, old) == Status::Ok);
  CACHE_CHECK(stage(path, Expectation::Present, &a, old.change, replacement) == Status::Ok);
  CACHE_CHECK(transferred(write_at(replacement, 0, "new", 3), 3));
  CACHE_CHECK(transferred(read_at(replacement, 0, buf, 3), 3) && buf[0]=='n');
  CACHE_CHECK(publish(replacement) == Status::Ok && commit(replacement) == Status::Ok);
  release(b);
  CACHE_CHECK(lookup(path.parent.node, path.name(), b) == Status::Ok);
  const u32 reads = data_read_counts[1];
  CACHE_CHECK(transferred(read_at(a, 0, buf, 3), 3) && buf[0]=='o');
  CACHE_CHECK(transferred(read_at(b, 0, buf, 3), 3) && buf[0]=='n');
  CACHE_CHECK(data_read_counts[1] == reads);
  return 0;
}
u32 exerciseFile(u32 id, ParentPath& path, NodeRef& a, NodeRef& b, u8* buf) {
  CACHE_CHECK(lookup(path.parent.node, path.name(), b) == Status::Ok);
  if (id == 1) { return repeatFile(path, a, b, buf); }
  CACHE_CHECK(transferred(write_at(a, 0, "old", 3), 3));
  CACHE_CHECK(transferred(read_at(b, 0, buf, 3), 3) && buf[0]=='o');
  if (id == 2) {
    CACHE_CHECK(truncate(a, 1) == Status::Ok && truncate(a, PAGE_SIZE + 9) == Status::Ok);
    CACHE_CHECK(transferred(read_at(b, 0, buf, PAGE_SIZE+10), PAGE_SIZE+9) && buf[0]=='o');
    for (u32 i = 1; i < PAGE_SIZE+9; ++i) { CACHE_CHECK(!buf[i]); }
    CACHE_CHECK(transferred(write_at(b, 3*PAGE_SIZE, "x", 1), 1));
    CACHE_CHECK(transferred(read_at(a, 2*PAGE_SIZE, buf, PAGE_SIZE+1), PAGE_SIZE+1));
    for (u32 i = 0; i < PAGE_SIZE; ++i) { CACHE_CHECK(!buf[i]); }
    CACHE_CHECK(buf[PAGE_SIZE]=='x');
  } else if (id == 3) {
    ParentPath dest;
    constexpr char name[] = "/home/user/cache-renamed";
    CACHE_CHECK(resolve_parent(ResolveMode::KernelAbsolute, nullptr, {name,sizeof(name)-1}, dest) == Status::Ok);
    const u32 reads = data_read_counts[1];
    Status s = rename(path, dest);
    if (s == Status::Ok) {
      release(b);
      s = lookup(dest.parent.node, dest.name(), b);
      if (s == Status::Ok) { s = remove(dest, NodeKind::Regular); }
    }
    release(dest);
    CACHE_CHECK(s == Status::Ok && transferred(read_at(b, 0, buf, 3), 3) && buf[0]=='o');
    CACHE_CHECK(data_read_counts[1] == reads);
  } else {
    Stage replacement;
    u32 error = replaceFile(path, a, b, buf, replacement);
    release(replacement);
    return error;
  }
  return 0;
}
u32 realFile(u32 id, u8* buf) {
  constexpr char name[] = "/home/user/cache-check";
  ParentPath path;
  CACHE_CHECK(resolve_parent(ResolveMode::KernelAbsolute, nullptr, {name,sizeof(name)-1}, path) == Status::Ok);
  NodeReservation slot;
  NodeRef a, b;
  u32 result = __LINE__;
  if (reserve_node(path.parent.node, NodeKind::Regular, slot) == Status::Ok &&
      create(path, NodeKind::Regular, slot, a) == Status::Ok) {
    result = exerciseFile(id, path, a, b, buf);
    if (id != 3 && remove(path, NodeKind::Regular) != Status::Ok && !result) { result = __LINE__; }
  }
  release(a); release(b); release(slot); release(path);
  return result;
}
// Two names point to key 2. The synthetic backend controls pin lifetime,
// overwrite errors and the exact moment an I/O wait releases the CPU.
void writableOps(BackendOps& ops) {
  ops.root = [](void*, u64& key) { key = 1; return Status::Ok; };
  ops.load = ops.stat = [](void* c, u64 key, BackendStat& st) {
    return static_cast<ReadTest*>(c)->faulted ? Status::Io : testStat(c,key,st);
  };
  ops.forget = [](void*, u64, ReclaimSink&) {};
  ops.lookup = [](void* c, u64, Name, u64& key) {
    key = 2;
    return static_cast<ReadTest*>(c)->missing ? Status::NotFound : Status::Ok;
  };
  ops.read_at = testRead;
  ops.write_at = [](void* c, u64, u64, const void* src, u32, WriteIntent, BackendCallContext&) {
    auto& t = *static_cast<ReadTest*>(c);
    t.version = *static_cast<const u8*>(src);
    return WriteResult{t.partial ? Status::Io : Status::Ok, 1, true};
  };
  ops.create = [](void* c, u64, Name, NodeKind, CreatedNode& out, BackendCallContext&) {
    auto& t = *static_cast<ReadTest*>(c);
    t.missing = false;
    t.version = 'c';
    out.key = 2;
    testStat(c, 2, out.stat);
    return MutationResult{Status::Ok,true};
  };
}
u32 reusedKey(ReadTest& t, ParentPath& path, NodeRef& a, NodeRef& b, NodeReservation& slot) {
  auto* buf = t.data;
  CACHE_CHECK(transferred(read_at(a, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0] == 2);
  release(a); release(b);
  // The real volume already covers reopen. Recycle the still-cached key now.
  t.missing = true;
  CACHE_CHECK(reserve_node(path.parent.node, NodeKind::Regular, slot) == Status::Ok);
  CACHE_CHECK(create(path, NodeKind::Regular, slot, a) == Status::Ok);
  CACHE_CHECK(transferred(read_at(a, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0]=='c' && t.calls[2]==2);
  return 0;
}
u32 exerciseMock(u32 id, ReadTest& t, ParentPath& path, NodeRef& a, NodeRef& b, NodeReservation& slot) {
  auto* buf = t.data + PAGE_SIZE;
  if (id == 5) { return reusedKey(t, path, a, b, slot); }
  if (id == 7) {
    t.pause = true; t.file = &a; activeRead = &t;
    if (task::startKernel(firstReader) < 0) { activeRead = nullptr; return __LINE__; }
    while (!t.entered && !t.completed) { t.wait.wait(t.wait.epoch(), ticks + 50); }
    const bool blocked = t.entered && !t.completed;
    auto r = write_at(b, 0, "w", 1);
    while (!t.completed) { t.wait.wait(t.wait.epoch(), ticks + 50); }
    activeRead = nullptr;
    CACHE_CHECK(blocked && transferred(r, 1) && transferred(t.result, PAGE_SIZE) && t.data[0]==2);
    CACHE_CHECK(transferred(read_at(a, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0]=='w' && t.calls[2]==2);
    CACHE_CHECK(transferred(read_at(b, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0]=='w' && t.calls[2]==2);
    return 0;
  }
  CACHE_CHECK(transferred(read_at(a, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0]==2);
  CACHE_CHECK(transferred(read_at(b, 0, buf, PAGE_SIZE), PAGE_SIZE) && t.calls[2]==1);
  t.partial = true;
  auto r = write_at(b, 0, "xy", 2);
  CACHE_CHECK(r.bytes == 1 && r.status == Status::Io);
  CACHE_CHECK(transferred(read_at(a, 0, buf, PAGE_SIZE), PAGE_SIZE) && buf[0]=='x' && buf[1]==3 && t.calls[2]==2);
  t.faulted = true;
  auto denied = read_at(a, 0, buf, PAGE_SIZE);
  CACHE_CHECK(denied.status == Status::Io && !denied.bytes && t.calls[2]==2);
  return 0;
}
u32 mockVolume(u32 id, ReadTest& t, BackendOps& ops, const PathRef& covered, bool again) {
  ParentPath path;
  MountRef mount;
  NodeReservation slot;
  NodeRef a, b;
  path.final_name[0]='a'; path.name_length=1;
  CACHE_CHECK(register_backend(ops,&t,false,mount,false,read_cached,invalidate_file) == Status::Ok);
  bool attached = id == 5 && attach_mount(mount, covered) == Status::Ok;
  u32 result = __LINE__;
  if ((id != 5 || attached) && retain(mount,path.parent.mount) == Status::Ok &&
      root(mount,path.parent.node) == Status::Ok && lookup(path.parent.node,path.name(),a) == Status::Ok &&
      lookup(path.parent.node,{"b",1},b) == Status::Ok) {
    if (again) {
      t.version = 'd';
      auto r = read_at(a,0,t.data,PAGE_SIZE);
      result = transferred(r,PAGE_SIZE) && t.data[0]=='d' && t.calls[2]==3 ? 0 : __LINE__;
    } else { result = exerciseMock(id,t,path,a,b,slot); }
  }
  release(slot); release(a); release(b); release(path);
  if ((attached && detach_mount(mount)!=Status::Ok) || unregister_backend(mount)!=Status::Ok) {
    panic("writable cache test mount retained",id,0);
  }
  return result;
}
u32 syntheticFile(u32 id, u8* buf) {
  BackendOps ops{};
  writableOps(ops);
  ReadTest t{};
  t.data = buf;
  PathRef covered;
  if (id == 5) {
    CACHE_CHECK(resolve(ResolveMode::KernelAbsolute,nullptr,{"/home/user",10},covered) == Status::Ok);
  }
  u32 result = mockVolume(id,t,ops,covered,false);
  if (id == 5 && !result) { result = mockVolume(id,t,ops,covered,true); }
  release(covered);
  return result;
}
#undef CACHE_CHECK
}
u32 test_writable(u32 id, u32* report) {
  auto* buf = static_cast<u8*>(kmalloc(2*PAGE_SIZE));
  if (!buf) { return __LINE__; }
  u32 error = id <= 4 ? realFile(id,buf) : 0;
  if (!error && id >= 5) { error = syntheticFile(id,buf); }
  kfree(buf);
  if (id == 1) {
    *report++ = data_read_counts[0];
    *report++ = samplePages;
    auto s = mm::cache::stats();
    *report++ = s.high.limit + s.low.limit;
    for (const auto& sample : samples) {
      *report++ = sample.commands; *report++ = sample.blocks; *report++ = sample.bytes;
      *report++ = sample.hits; *report++ = sample.bypasses; *report++ = sample.checksum; *report++ = sample.runs;
    }
  }
  return error;
}
