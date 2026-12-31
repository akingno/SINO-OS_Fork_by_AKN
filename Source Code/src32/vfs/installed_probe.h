// Private ShellBridge VM only. There is no caller-supplied path, digest or
// authorization. The packaged hello is the sole approved fixture.
#include "../fs/ext2/startup.h"
namespace vfs::installed {
namespace {
struct Fixture {
  ParentPath target, move;
  PathRef source, visible;
  Stage candidate, replacement;
  NodeRef early;
  u8 page[xqtb::Page];
};
Status prepare_fixture(Fixture& f, Approval& a, const char* mode) {
  const char* path = streq(mode,"replay") ? "/home/user/replay.xqtb" : "/home/user/hello-dev.xqtb";
  Status s = resolve_parent(ResolveMode::KernelAbsolute,nullptr,{path,strlen(path)},f.target);
  if (s != Status::Ok) { return s; }
  s = stage(f.target,Expectation::Absent,nullptr,0,f.candidate);
  if (s != Status::Ok) { return s; }
  s = resolve(ResolveMode::KernelAbsolute,nullptr,{"/apps/hello.xqtb",16},f.source);
  if (s != Status::Ok) { return s; }
  NodeStat st{};
  s = stat(f.source.node,st);
  if (s != Status::Ok || !fs::ext2::system_node(st)) { return Status::Corrupt; }
  a.bytes = st.size;
  Sha256 hash;
  for (u64 offset = 0; offset < st.size;) {
    u32 count = st.size-offset > sizeof(f.page) ? sizeof(f.page) : (u32)(st.size-offset);
    IoResult r = read_at(f.source.node,offset,f.page,count);
    if (r.status != Status::Ok || r.bytes != count) { return Status::Io; }
    hash.add(f.page,count);
    if (!offset && streq(mode,"format")) { f.page[0] = 0; }
    r = write_at(f.candidate,offset,f.page,count);
    if (r.status != Status::Ok || r.bytes != count) { return Status::Io; }
    offset += count;
  }
  hash.finish(a.sha256);
  return retain(Access::data(f.candidate),f.early);
}
Status check_aliases(Fixture& f) {
  constexpr char path[] = "/home/other.xqtb";
  Status s = resolve_parent(ResolveMode::KernelAbsolute,nullptr,{path,sizeof(path)-1},f.move);
  if (s != Status::Ok) { return s; }
  NodeStat st{};
  s = stat(f.early,st);
  if (s != Status::Ok || !st.readonly || executable_status(f.early) != Status::Denied ||
      write_at(f.early,0,"x",1).status != Status::ReadOnly ||
      append(f.early,"x",1).status != Status::ReadOnly ||
      truncate(f.early,0) != Status::ReadOnly ||
      rename(f.target,f.move) != Status::ReadOnly ||
      remove(f.target,NodeKind::Regular) != Status::ReadOnly) { return Status::Corrupt; }
  s = stage(f.target,Expectation::Present,&f.early,st.change,f.replacement);
  if (s == Status::Ok) { s = publish(f.replacement); }
  if (s != Status::ReadOnly) { return Status::Corrupt; }
  constexpr char app[] = "/installed/hello-dev.xqtb";
  s = resolve(ResolveMode::KernelAbsolute,nullptr,{app,sizeof(app)-1},f.visible);
  if (s != Status::Ok) { return s; }
  NodeStat view_stat{};
  if (stat(f.visible.node,view_stat) != Status::Ok || !view_stat.readonly ||
      fs::ext2::system_node(view_stat) || fs::ext2::trusted_program(view_stat,"/boot/conhost.xqtb") ||
      executable_status(f.visible.node) != Status::Ok ||
      write_at(f.visible.node,0,"x",1).status != Status::ReadOnly) { return Status::Corrupt; }
  return Status::Ok;
}
Status exercise(Fixture& f, const char* mode) {
  Approval a{{"hello-dev",9},0,{}};
  Status s = prepare_fixture(f,a,mode);
  if (s != Status::Ok) { return s; }
  if (streq(mode,"digest")) { a.sha256[0] ^= 1; }
  else if (streq(mode,"size")) { ++a.bytes; }
  else if (streq(mode,"system")) { a.application = {"hello",5}; }
  else if (streq(mode,"role")) { a.application = {"conhost",7}; }
  else if (streq(mode,"path")) { a.application = {"../x",4}; }
  else if (!streq(mode,"format") && !streq(mode,"publish") && !streq(mode,"replay")) { return Status::Invalid; }
  s = publish_initial(a,f.candidate);
  if (s != Status::Ok) { return s; }
  if (publish_initial(a,f.candidate) != Status::Denied) { return Status::Corrupt; }
  return check_aliases(f);
}
}
Status probe(const char* mode) {
  auto* f = static_cast<Fixture*>(kzalloc(sizeof(Fixture)));
  if (!f) { return Status::NoMemory; }
  Status s = exercise(*f,mode);
  release(f->visible);
  release(f->early);
  release(f->replacement);
  release(f->candidate);
  release(f->source);
  release(f->move.parent);
  release(f->target.parent);
  kfree(f);
  return s;
}
}
