#ifndef SINO_VFS_VFS_H
#define SINO_VFS_VFS_H
#include "../types.h"

namespace vfs {
enum class Status : i32 {
  Ok = 0, Invalid = -1, NoMemory = -2, Denied = -3, NotFound = -4,
  Busy = -5, Again = -6, Io = -7, Limit = -8, BadHandle = -9,
  Exists = -10, Changed = -11, Closed = -12, Timeout = -13,
  NoSpace = -14, NotSupported = -15, CrossDevice = -16, ReadOnly = -17,
  NotDirectory = -18, IsDirectory = -19, NotEmpty = -20,
  NameTooLong = -21, Corrupt = -22, FileTooLarge = -23, Loop = -24
};
enum class NodeKind : u32 { Regular = 1, Directory = 2, Symlink = 3, Other = 4 };
struct FileIdentity { u64 mount_id, object_key; };
constexpr bool operator==(FileIdentity a, FileIdentity b) {
  return a.mount_id == b.mount_id && a.object_key == b.object_key;
}
constexpr bool operator!=(FileIdentity a, FileIdentity b) { return !(a == b); }
struct Name { const char* bytes; u32 length; };
constexpr u32 NameMax = 255;
struct NodeStat {
  FileIdentity identity;
  u64 instance, change, directory_change, size;
  NodeKind kind;
  u32 uid, gid, mode, links;
  u64 access_time, modify_time, change_time;
};
// Byte count is separate from errors and is always bounded by the u32 request.
struct IoResult { Status status; u32 bytes; };
struct BackendOps;
namespace detail { struct Mount; struct Node; struct Access; }

// Explicit ownership: never copy a reference. retain(src, empty_dst) can fail;
// release clears it. No destructor performs hidden cleanup or device access.
template<typename T> class Reference {
  T* pointer_ = nullptr;
  friend struct detail::Access;
public:
  constexpr Reference() = default;
  Reference(const Reference&) = delete;
  Reference& operator=(const Reference&) = delete;
  bool valid() const { return pointer_ != nullptr; }
};
using MountRef = Reference<detail::Mount>;
using NodeRef = Reference<detail::Node>;
// Position in a mounted namespace. The walker keeps its parent/name stack per
// request; neither this pair nor a node invents a unique name for a hard link.
struct PathRef { MountRef mount; NodeRef node; };
Status retain(const MountRef&, MountRef&);
Status retain(const NodeRef&, NodeRef&);
Status retain(const PathRef&, PathRef&);
void release(MountRef&);
void release(NodeRef&);
void release(PathRef&);
u64 mount_identity(const MountRef&);
Status root(const MountRef&, NodeRef&);
Status lookup(const NodeRef& parent, Name, NodeRef&);
Status stat(const NodeRef&, NodeStat&);

// Length excludes NUL. ABI callers copy the complete path before entering VFS.
constexpr u32 PathBytes = 4096, ParentWalkLimit = PathBytes / 2;
struct PathView { const char* bytes; u32 length; };
enum class ResolveMode : u32 { KernelAbsolute, Beneath };
struct ParentPath {
  PathRef parent;
  char final_name[NameMax];
  u32 name_length = 0;
  bool require_directory = false;
  Name name() const { return {final_name, name_length}; }
};
Status namespace_root(PathRef&);
// KernelAbsolute requires a leading slash and null anchor. Beneath requires a
// directory anchor and a relative path; trying to leave that anchor is Denied.
Status resolve(ResolveMode, const PathRef* anchor, PathView, PathRef&);
// Resolve only existing intermediate directories. The final ordinary name may
// be absent; the mutation dispatcher enforces require_directory on that target.
Status resolve_parent(ResolveMode, const PathRef* anchor, PathView, ParentPath&);
void release(ParentPath&);
// The target has exactly one transient operation reference. Any additional
// direct directory reference protects that directory, not all its ancestors.
Status namespace_change_status(const NodeRef& target);
Status directory_move_status(const PathRef& source, const PathRef& target_parent);

enum class Operation : u32 {
  Root, Lookup, Stat, Iterate, ReadAt, Create, Remove, Rename,
  WriteAt, Truncate, Stage, Publish, Commit
};
// Capability/readonly preflight for dispatchers; never invokes a mutation.
Status operation_status(const NodeRef&, Operation);

enum class ChangeKind : u32 { Content, DirectoryEntries };
class ChangeTicket {
  NodeRef node_;
  u64 change_ = 0, directory_ = 0;
  friend struct detail::Access;
};
// Reserve nonwrapping tokens BEFORE a backend mutation. Failures without effects
// keep the visible tokens; finish is allocation-free and cannot fail afterwards.
// changed describes actual visible effects: a partial write followed by I/O
// failure still changes the token, while a failure before any effect does not.
Status prepare_change(const NodeRef&, ChangeKind, ChangeTicket&);
void finish_change(ChangeTicket&, bool changed);

enum class Expectation : u32 { Present, Absent };
class Observation {
  NodeRef parent_, target_;
  char name_[NameMax];
  u32 length_ = 0;
  u64 change_ = 0;
  Expectation expectation_ = Expectation::Absent;
  friend struct detail::Access;
};
// The ABI adapter must first validate the live FILE handle/rights, then pass
// its owned NodeRef. A change integer alone can never stand in for that handle.
// These helpers own only the stage's observation, not its data/publication.
Status observe(const NodeRef& parent, Name, Expectation, const NodeRef* file,
               u64 expected_change, Observation&);
Status check_observation(const Observation&);
void release(Observation&);
}
#endif
