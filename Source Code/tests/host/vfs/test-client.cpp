#include "sdk-support.h"
#include "../../../user/platform/include/directory_walk.h"
#include "../../../user/platform/include/fs_client.h"
#include "../../../user/shell/pvsh_parse.h"
#include "../../../user/shell/shell_completion.h"
namespace client = pavonis::fs_client;
struct ClientHarness : Harness {
  ClientHarness() { base.backend.ops.iterate = iterate; }
};
struct Heap {
  u32 requests = 0, live = 0, released = 0;
  bool fail = false;
  static void* allocate(void* p, u32 bytes) {
    auto& h = *static_cast<Heap*>(p); ++h.requests;
    if (h.fail) { return nullptr; }
    void* block = std::malloc(bytes); if (block) { ++h.live; } return block;
  }
  static void release(void* p, void* block) {
    auto& h = *static_cast<Heap*>(p); assert(h.live && block); --h.live; ++h.released; std::free(block);
  }
  client::Memory memory() { return {this, allocate, release}; }
};
static u32 visible(const Harness& h) {
  u32 result = 0; for (const auto& slot : h.slots) { if (slot.visible) { ++result; } } return result;
}
static void longnames() {
  pavonis::shell_completion::Word word;
  for(const char* text : {"cat \"space na", "cat 'space na", "cat space\\ na"}) {
    STATUS(pavonis::shell_completion::locate(text,(u32)std::strlen(text),(u32)std::strlen(text),word),S_OK);
    assert(word.begin==4 && !word.command && std::string(word.prefix)=="space na");
  }
  for(const char* text : {"echo x>spa", "echo x>>spa"}) {
    STATUS(pavonis::shell_completion::locate(text,(u32)std::strlen(text),(u32)std::strlen(text),word),S_OK);
    assert(!word.command && std::string(word.prefix)=="spa" && word.end==std::strlen(text));
  }
  for(const char* text : {"cat x|ec", "a&&ec", "a||ec", "a; >out ec", "2>&1 ec", "cat $X|ec"}) {
    const auto size=(u32)std::strlen(text);
    STATUS(pavonis::shell_completion::locate(text,size,size,word),S_OK);
    assert(word.command && std::string(word.prefix)=="ec" && word.begin==size-2);
  }
  for(const char* text : {"<in", "a|2>>in", "cat 0<in", "cat 'a|b' in"}) {
    const auto size=(u32)std::strlen(text);
    STATUS(pavonis::shell_completion::locate(text,size,size,word),S_OK);
    assert(!word.command && std::string(word.prefix)=="in");
  }
  {
    using namespace pavonis::aliases;
    Entry overrides[]={{"md","echo","echo"},{"newdir","mkdir","mkdir"}};
    active={overrides,2};
    for (const char* text : {"md -","newdir -"}) {
      const auto size=(u32)std::strlen(text);
      STATUS(pavonis::shell_completion::locate(text,size,size,word),S_OK);
      assert(word.mkdirOption==(text[0]=='n'));
    }
    active={};
  }
  for (const char* text : {"mkdir -","echo a; md -p","mkdir 2>err -"}) {
    const auto size=(u32)std::strlen(text);
    STATUS(pavonis::shell_completion::locate(text,size,size,word),S_OK);
    assert(word.mkdirOption && !word.command);
  }
  for (const char* text : {"mkdir -- -","mkdir a -","mkdir >-","mkdir | rm -","touch -"}) {
    const auto size=(u32)std::strlen(text);
    STATUS(pavonis::shell_completion::locate(text,size,size,word),S_OK);
    assert(!word.mkdirOption);
  }
  const char* middle="cat 'space wrong' tail";
  STATUS(pavonis::shell_completion::locate(middle,(u32)std::strlen(middle),11,word),S_OK);
  assert(word.begin==4 && word.end==17 && std::string(word.prefix)=="space ");

  ClientHarness h; Heap heap; client::Session session;
  STATUS(session.initialize(1, heap.memory()), S_OK);
  std::string prefix(31, 'n'), a = prefix + "-alpha", b = prefix + "-beta";
  u64 ka = h.script().add(1, a, NodeKind::Regular, "A");
  u64 kb = h.script().add(1, b, NodeKind::Regular, "B");
  std::string special = R"(space \"';&$`*?|<>)";
  h.script().add(1, special, NodeKind::Regular, "special");
  std::string control = "raw\n"; control += (char)0xff;
  h.script().add(1, control, NodeKind::Regular, "control");
  h.script().add(1, std::string(255, 'z'), NodeKind::Regular, "max");
  u32 seen = 0; std::vector<std::string> raw, displayed;
  STATUS(session.scan(h.client, ".", [&](int dir, const pavonis::directory_v2::EntryView& entry) {
    ++seen; char text[1021]; STATUS(client::display_name(entry, text, sizeof(text)), S_OK);
    raw.emplace_back(entry.name, entry.name_bytes); displayed.emplace_back(text);
    FileStatV2 stat{}; STATUS(client::stat_child(h.client, dir, entry, stat), S_OK);
    assert(stat.object_key == entry.object_key);
    int file = h.client.open(dir, entry.name, FS_READ); assert(file > 0);
    char data[8]{}; int got = h.client.read(file, 0, data, sizeof(data)); assert(got > 0);
    if (entry.object_key == ka) { assert(got == 1 && data[0] == 'A'); }
    if (entry.object_key == kb) { assert(got == 1 && data[0] == 'B'); }
    STATUS(h.client.close(file), S_OK); return S_OK;
  }, FS_READ | FS_LOOKUP | FS_ENUM), S_OK);
  assert(seen == 5 && raw[0] == a && raw[1] == b && raw[3] == control);
  assert(displayed[0] == a && displayed[1] == b && displayed[3] == "raw\\x0a\\xff");
  assert(displayed[2] != special && raw[2] == special); // Backslash escapes only in display.
  client::Completion result{};
  STATUS(session.complete(h.client, ".", prefix.c_str(), result), S_OK);
  assert(result.matches == 2 && std::string(result.common) == prefix + "-");
  STATUS(session.complete(h.client, ".", special.c_str(), result), S_OK);
  char line[1024] = "cat s tail"; u32 length = (u32)std::strlen(line), cursor = 5;
  STATUS(session.apply_completion(line, sizeof(line), length, cursor, 4, 5), S_OK);
  ShellWords words{}; assert(shell_parse(line, length, &words) == 0 && words.argc == 3);
  assert(std::string(words.bytes + words.offsets[1]) == special && std::string(words.bytes + words.offsets[2]) == "tail");
  int file = h.client.open(1, words.bytes + words.offsets[1], FS_READ); assert(file > 0); STATUS(h.client.close(file), S_OK);
  // Unknown type is not stat'ed speculatively; regular files add a word separator.
  STATUS(session.complete(h.client, ".", "z", result), S_OK);
  assert(result.matches == 1 && std::strlen(result.common) == 255);
  char maximum[1024] = "z"; length = cursor = 1;
  STATUS(session.apply_completion(maximum, sizeof(maximum), length, cursor, 0, 1), S_OK);
  assert(length == 256 && maximum[255] == ' ');
  STATUS(session.complete(h.client, ".", "raw", result), S_OK);
  char unchanged[] = "cat raw"; length = cursor = 7;
  STATUS(session.apply_completion(unchanged, sizeof(unchanged), length, cursor, 4, 7), S_NOTSUPPORTED);
  assert(std::string(unchanged) == "cat raw" && length == 7 && cursor == 7);
  assert(visible(h) == 1 && heap.requests == 1);
  session.release(); assert(!heap.live && heap.released == 1);
}
static void completion() {
  ClientHarness h; Heap heap; client::Session session;
  client::Policy policy; policy.directory_bytes = 512;
  STATUS(session.initialize(1, heap.memory(), policy), S_OK);
  for (u32 i = 0; i < 140; ++i) { h.script().add(1, "common-alpha-" + std::to_string(i)); }
  // The match after the first 128 changes the common prefix.
  h.script().add(1, "common-beta");
  u32 stats = h.script().stats, loads = h.script().loads;
  client::Completion result{};
  STATUS(session.complete(h.client, ".", "com", result), S_OK);
  assert(result.matches == 141 && result.stored == 128 && result.more && std::string(result.common) == "common-");
  assert(h.script().iterations > 1 && h.script().iterations < 141 && h.script().stats == stats && h.script().loads == loads);
  const client::Candidate* buffer = session.candidate(0); assert(buffer && !session.candidate(128));
  for (u32 tab = 0; tab < 4; ++tab) {
    STATUS(session.complete(h.client, ".", "com", result), S_OK);
    assert(session.candidate(0) == buffer && heap.requests == 1 && visible(h) == 1);
    char line[32] = "cat com"; u32 length = 7, cursor = 7;
    STATUS(session.apply_completion(line, sizeof(line), length, cursor, 4, 7), S_OK);
    assert(std::string(line) == "cat common-" && cursor == length);
  }
  // Consumers can stream every entry for display rather than misreport a full list.
  u32 count = 0;
  STATUS(session.scan(h.client, ".", [&](int, const pavonis::directory_v2::EntryView&) { ++count; return S_OK; }), S_OK);
  assert(count == 141);
  auto dir = h.script().add(1, "folder", NodeKind::Directory); (void)dir;
  STATUS(session.complete(h.client, ".", "fold", result), S_OK);
  char line[64] = "cd fold"; u32 length = 7, cursor = 7;
  STATUS(session.apply_completion(line, sizeof(line), length, cursor, 3, 7), S_OK);
  assert(std::string(line) == "cd folder/");
  STATUS(session.change_directory(h.client, "folder/../folder"), S_OK);
  assert(std::string(session.cwd()) == "folder" && std::string(session.previous_cwd()).empty());
  STATUS(session.back(h.client), S_OK); assert(std::string(session.cwd()).empty() && std::string(session.previous_cwd()) == "folder");
  STATUS(session.back(h.client), S_OK); assert(std::string(session.cwd()) == "folder");
  session.release(); assert(!heap.live && heap.released == 1);
  client::Policy prefix_only; prefix_only.candidates = 0;
  STATUS(session.initialize(1, heap.memory(), prefix_only), S_OK);
  STATUS(session.complete(h.client, ".", "com", result), S_OK);
  assert(result.matches == 141 && !result.stored && result.more && !session.candidate(0)); session.release();
}
static void failure() {
  ClientHarness h; Heap heap; client::Session session;
  char line[16] = "cat x"; u32 length = 5, cursor = 5;
  heap.fail = true; STATUS(session.initialize(1, heap.memory()), S_NOMEM);
  assert(!heap.live && std::string(line) == "cat x" && std::string(session.cwd()).empty());
  heap.fail = false; STATUS(session.initialize(1, heap.memory()), S_OK);
  u64 a = h.script().add(1, "a", NodeKind::Directory); h.script().add(a, "inside");
  h.script().add(1, "b"); h.script().add(1, "xlong-name");
  STATUS(session.change_directory(h.client, "a"), S_OK);
  std::string cwd = session.cwd(), previous = session.previous_cwd();
  for (const char* path : {"/missing/../a", "/b/../a", "/../a"}) {
    int wanted = path[1] == 'm' ? S_NOTFOUND : path[1] == 'b' ? S_NOTDIR : S_DENIED;
    STATUS(session.change_directory(h.client, path), wanted);
    assert(std::string(session.cwd()) == cwd && std::string(session.previous_cwd()) == previous && visible(h) == 1);
  }
  char path[4096] = "sentinel";
  STATUS(session.path("missing/../inside", path, sizeof(path)), S_OK);
  assert(std::string(path) == "a/missing/../inside");
  STATUS(h.client.open(1, path, FS_READ), S_NOTFOUND);
  STATUS(session.path("../b/../a", path, sizeof(path)), S_OK);
  STATUS(h.client.open(1, path, FS_READ), S_NOTDIR);
  char small[8] = "keep";
  STATUS(session.path("too-long", small, sizeof(small)), S_LIMIT); assert(std::string(small) == "keep");
  STATUS(client::join_path("a", "你好", path, sizeof(path)), S_OK);
  assert(std::string(path) == "a/你好");
  STATUS(client::join_path("", std::string(255,'x').c_str(), path, sizeof(path)), S_OK);
  std::string oversized(256, 'x'); STATUS(session.path(oversized.c_str(), path, sizeof(path)), S_NAMETOOLONG);
  std::string full;
  for (u32 i = 0; i < 16; ++i) { if (i) { full += '/'; } full += std::string(255, 'p'); }
  assert(full.size() == 4095);
  STATUS(client::join_path("", full.c_str(), path, sizeof(path)), S_OK); assert(std::strlen(path) == 4095);
  STATUS(client::join_path("a", full.c_str(), path, sizeof(path)), S_NAMETOOLONG);
  STATUS(client::copy_destination("a/file", "dst", path, sizeof(path)), S_OK); assert(std::string(path) == "dst/file");
  STATUS(client::copy_destination("file", full.c_str(), path, sizeof(path)), S_NAMETOOLONG);
  STATUS(client::copy_destination(oversized.c_str(), "dst", path, sizeof(path)), S_NAMETOOLONG);
  STATUS(client::copy_destination("file", oversized.c_str(), path, sizeof(path)), S_NAMETOOLONG);
  STATUS(session.change_directory(h.client, "/"), S_OK);
  client::Completion result{}; STATUS(session.complete(h.client, ".", "x", result), S_OK);
  STATUS(session.apply_completion(line, sizeof(line), length, cursor, 4, 5), S_OK);
  char tiny[] = "cat x"; length = cursor = 5;
  STATUS(session.apply_completion(tiny, sizeof(tiny), length, cursor, 4, 5), S_LIMIT);
  assert(std::string(tiny) == "cat x" && length == 5 && cursor == 5);
  auto before = result; h.corrupt_directory = true;
  STATUS(session.complete(h.client, ".", "", result), S_CORRUPT);
  assert(std::memcmp(&before, &result, sizeof(result)) == 0 && !session.candidate(0));
  assert(std::string(session.cwd()).empty() && std::string(session.previous_cwd()) == "a" && visible(h) == 1);
  h.corrupt_directory = false; h.fail_prepare = 1;
  STATUS(session.change_directory(h.client, "a"), S_NOMEM);
  assert(std::string(session.cwd()).empty() && std::string(session.previous_cwd()) == "a"); h.fail_prepare = 0;
  // A callback error also closes the borrowed temporary directory handle.
  STATUS(session.scan(h.client, ".", [](int, const pavonis::directory_v2::EntryView&) { return S_IO; }), S_IO);
  assert(visible(h) == 1); session.release();
  client::Policy limited; limited.entries = 2;
  STATUS(session.initialize(1, heap.memory(), limited), S_OK);
  before = result; STATUS(session.complete(h.client, ".", "", result), S_LIMIT);
  assert(std::memcmp(&before, &result, sizeof(result)) == 0 && !session.candidate(0) && visible(h) == 1); session.release();
  limited.entries = 16384; limited.directory_bytes = 32; limited.batches = 1;
  STATUS(session.initialize(1, heap.memory(), limited), S_OK);
  STATUS(session.complete(h.client, ".", "", result), S_LIMIT); assert(visible(h) == 1); session.release();
  assert(!heap.live && heap.requests == heap.released + 1);
  using namespace pavonis::walk;
  static Workspace workspace;
  int canceled=0,leaves=0,pruned=0,files=0;
  auto stop=[&](const Visit& v) {
    if (v.event==Event::Cancel) { ++canceled; }
    if (v.event==Event::Leave) { ++leaves; }
    return v.event==Event::Enter && v.depth ? Action::Stop : Action::Continue;
  };
  STATUS(tree(h.client,1,"",".",workspace,stop),S_INTERRUPTED);
  assert(canceled==2 && !leaves && visible(h)==1);
  auto prune=[&](const Visit& v) {
    if (v.event==Event::Pruned) { ++pruned; }
    if (v.event==Event::Entry) { ++files; assert(v.depth==1); }
    if (v.event==Event::Leave) { ++leaves; }
    return v.event==Event::Enter && v.depth ? Action::Prune : Action::Continue;
  };
  STATUS(tree(h.client,1,"",".",workspace,prune),S_OK);
  assert(leaves==1 && pruned==1 && files>=2 && visible(h)==1);

}
static void walkChanges() {
  using namespace pavonis::walk;
  static Workspace workspace;
  // Mutate the backing directory behind a pinned frame. Reusing its old
  // cookie on the new binding would silently return the wrong subtree.
  for (bool recreate : {false,true}) {
    ClientHarness moved;
    auto& disk=moved.script();
    u64 parent=disk.add(1,"parent",NodeKind::Directory);
    disk.add(parent,"child",NodeKind::Directory);
    int errors=0,normal=0;
    auto replace=[&](const Visit& v) {
      if (v.depth==1 && v.event==Event::Leave) {
        disk.entries[0].name="away";
        if (recreate) { disk.add(1,"parent",NodeKind::Directory); }
      }
      if (v.event==Event::Error) { ++errors; }
      if (v.depth==0 && v.event==Event::Leave) { ++normal; }
      return Action::Continue;
    };
    STATUS(tree(moved.client,1,"","parent",workspace,replace),recreate?S_CHANGED:S_NOTFOUND);
    assert(errors && !normal && visible(moved)==1);
  }
  ClientHarness deep;
  u64 key=1;
  for (unsigned i=0;i<140;++i) { deep.script().add(1,"item"+std::to_string(i)); }
  for (unsigned i=0;i<70;++i) { key=deep.script().add(key,"d",NodeKind::Directory); }
  int incomplete=0,normal=0,seen=0;
  auto inspect=[&](const Visit& v) {
    if (v.event==Event::Error) { ++incomplete; }
    if (v.event==Event::Leave) { ++normal; }
    if (v.event==Event::Entry) { ++seen; }
    return Action::Continue;
  };
  STATUS(tree(deep.client,1,"",".",workspace,inspect),S_LIMIT);
  assert(incomplete && !normal && seen==140 && visible(deep)==1);
}
int main() {
  longnames(); assert(!allocations); std::puts("PASS vfs.client.longnames");
  completion(); assert(!allocations); std::puts("PASS vfs.client.completion");
  failure(); walkChanges(); assert(!allocations); std::puts("PASS vfs.client.failure");
}
