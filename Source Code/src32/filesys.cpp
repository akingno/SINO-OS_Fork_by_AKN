/* File objects own VFS OpenFile bindings; ext2 requests may sleep. */
#include "filesys.h"
#include "task/task.h"
#include "mm/uaccess.h"
#include "vfs/authority.h"
#include "vfs/abi.h"
#include "vfs/open_file.h"
#include "panic.h"
#include "lib/kstring.h"
#include "mm/kmalloc.h"
#include "mm/page.h"
#include "mm/maintenance.h"

static Object* file_object(Handle* owner, u32 h) {
  const ObjType types[] = {ObjType::DIRECTORY, ObjType::FILE, ObjType::STAGING};
  for (auto type : types) {
    Object* object = handle_get(owner, h, type, 0); if (object) { return object; }
  }
  return nullptr;
}
void filesys_close(int pointer) { vfs::close_open_file((vfs::OpenFile*)pointer); }
bool filesys_release_step(int pointer, u32& cursor, mm::MaintenanceBudget& budget, vfs::ReleaseFence** waiting) {
  vfs::Status error;
  auto* file = (vfs::OpenFile*)pointer;
  return vfs::release_open_file_step(file, cursor, budget, error, waiting);
}
int filesys_acquire_directory(Handle* owner, u32 h, u32 rights) {
  vfs::Status status = vfs::directory_rights(rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* directory = handle_get(owner, h, ObjType::DIRECTORY, 0);
  if (!directory) { return S_BADHANDLE; }
    vfs::RequestBinding binding;
    status = vfs::open_file_binding(*(vfs::OpenFile*)directory->value, owner[(h & 255)-1].rights, directory, binding);
    if (status != vfs::Status::Ok) { return (int)status; }
  // The binding validated this exact slot/cookie/type/lifetime; kernel work is serial.
  status = vfs::delegation_rights(owner[(h & 255) - 1].rights, rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* o = handle_get(owner, h, ObjType::DIRECTORY, 0);
  o->refs++;
  return (int)(o - objects);
}

int filesys_boot_execute(Handle* owner) {
  return filesys_root_directory(owner,"/boot",FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE);
}
int filesys_workspace(Handle* owner) {
  return filesys_root_directory(owner,"/home/user",FS_RIGHTS & ~FS_EXECUTE);
}
int filesys_pin_root(u32 index, u32 rights, vfs::WorkingDirectory*& cwd, bool start_home) {
  using namespace vfs;
  Object* object = &objects[index]; // RunData holds the already delegated directory.
  RequestBinding binding;
  AuthorityContext authority;
  PathRef root;
  auto status = open_file_binding(*(OpenFile*)object->value, rights, object, binding);
  if (status == Status::Ok) { status = authority_context(*binding.directory, rights, authority); }
  if (status == Status::Ok) { status = authority_resolve(authority, {".",1}, FS_LOOKUP, root); }
  if (status == Status::Ok) { status = pin_directory(root, start_home ? PathView{"home/user",9} : PathView{".",1}, cwd); }
  release(root);
  return (int)status;
}

// Select the logical root for absolute paths. VFS handles relative paths
// directly from the pinned cwd, including all intermediate components.
static vfs::Status legacy_path(char* path, u32& length, bool& boot) {
  using vfs::Status;
  if (!length) { return Status::Invalid; }
  if (path[0] == '/') {
    u32 start = 1;
    while (path[start] == '/') { ++start; }
    auto prefix = [&](const char* name) {
      u32 i = 0;
      while (name[i] && path[start+i] == name[i]) { ++i; }
      return !name[i] && (!path[start+i] || path[start+i] == '/');
    };
    boot = prefix("boot");
    if (boot) { start += 4; }
    else if (prefix("home/user")) { start += 9; }
    while (path[start] == '/') { ++start; }
    length -= start;
    for (u32 i = 0; i <= length; ++i) { path[i] = path[start+i]; }
    if (!length) { path[0] = '.'; path[1] = 0; length = 1; }
  }
  return Status::Ok;
}

int filesys_chdir(vfs::WorkingDirectory*& cwd, u32* pd, u32 address, bool legacy) {
  if (!cwd) { return S_NOTFOUND; }
  auto* path = static_cast<char*>(kmalloc(vfs::PathBytes));
  if (!path) { return S_NOMEM; }
  int status = copy_string_from_user(pd, path, address, vfs::PathBytes);
  auto* base = vfs::share_cwd(cwd);
  vfs::WorkingDirectory* next = nullptr;
  if (!status) {
    bool boot = false;
    u32 length = strlen(path);
    const bool from_cwd = !legacy || path[0] != '/';
    if (legacy) status = (int)legacy_path(path, length, boot);
    if (boot) { status = S_DENIED; }
    if (!status) { status = (int)vfs::pin_directory(vfs::cwd_root(base), {path,length,from_cwd ? base : nullptr}, next); }
  }
  kfree(path);
  if (!status) {
    auto* old = cwd;
    cwd = next;
    vfs::drop_cwd(old);
  }
  vfs::drop_cwd(base);
  return status;
}

// The production request adapter borrows the caller's active address space.
// Its only lifetime pins are references in the existing Object table.
namespace filesys_adapter {
using vfs::Status;
struct Context {
  Handle* owner; u32* pd; const RenameSpec* rename;
  vfs::WorkingDirectory* cwd = nullptr;
  u32 root = 0, boot = 0, paths[2]{}, copied = 0, bound = 0;
  bool use_cwd[2]{};
  ~Context() { vfs::drop_cwd(cwd); }
};
Status prepare(void* opaque, vfs::UserRegion region, vfs::UserAccess access, void*& out) {
  auto& c = *static_cast<Context*>(opaque);
  int result = uaccess_prepare(c.pd, region.address, region.bytes,
      access == vfs::UserAccess::Read ? UserAccess::READ : UserAccess::WRITE);
  if (!result) { out = (void*)region.address; }
  return (Status)result;
}
Status copy_path(void* opaque, u32 address, char* out, u32 capacity, u32& length) {
  auto& c = *static_cast<Context*>(opaque); length = 0;
  while (length < capacity) {
    u32 span = 4096 - (address & 4095);
    if (span > capacity - length) { span = capacity - length; }
    int status = uaccess_prepare(c.pd, address, span, UserAccess::READ);
    if (status) { return (Status)status; }
    for (u32 i = 0; i < span; ++i) {
      char ch = ((const char*)address)[i]; out[length++] = ch;
      if (!ch) {
        --length;
        if (!c.cwd) { return Status::Ok; }
        bool boot = false;
        if (c.copied >= 2) { return Status::Invalid; }
        c.use_cwd[c.copied] = !c.boot || out[0] != '/';
        auto result = c.boot ? legacy_path(out, length, boot) : Status::Ok;
        c.paths[c.copied++] = boot ? c.boot : c.root;
        return result;
      }
    }
    if (address > ~0u - span) { return Status::Invalid; }
    address += span;
  }
  return Status::NameTooLong;
}
Status decode(void* opaque, const vfs::RequestInput& input, const void* header, vfs::RequestSpec& out) {
  auto& c = *static_cast<Context*>(opaque);
  return vfs::decode_file_request(input, c.rename ? c.rename : header, out);
}
void encode(void*, vfs::RequestKind kind, const vfs::RequestOutcome& result, void* out, u32 bytes) {
  vfs::encode_file_result(kind, result, out, bytes);
}
Status acquire(void* opaque, u32 handle, vfs::RequestBinding& out) {
  auto& c = *static_cast<Context*>(opaque);
  const bool fromCwd = handle == FS_AT_CWD && c.cwd && c.bound < c.copied;
  const bool use_cwd = fromCwd && c.use_cwd[c.bound];
  if (fromCwd) {
    handle = c.paths[c.bound++];
  }
  Object* object = file_object(c.owner, handle);
  if (!object) { return Status::BadHandle; }
  Status status = vfs::open_file_binding(*(vfs::OpenFile*)object->value,
      c.owner[(handle & 255)-1].rights, object, out);
  if (status == Status::Ok) {
    if (use_cwd) { out.cwd = c.cwd; }
    ++object->refs;
  }
  return status;
}
void drop(void*, vfs::RequestBinding& binding) {
  object_unref((Object*)binding.lease - objects); binding = {};
}
void discard(vfs::OpenFile*& file) {
  vfs::close_open_file(file);
  mm::MaintenanceStats stats{}; mm::MaintenanceBudget budget{}; budget.begin(stats); budget.turn();
  u32 cursor = 0; Status error;
  // Only an empty, never published payload can reach this fixed-size unwind.
  if (!vfs::release_open_file_step(file, cursor, budget, error)) { panic("Empty open cleanup", cursor, 0); }
}
Status reserve(void* opaque, vfs::BindingKind kind, u32 rights, vfs::ReservedOpen& out) {
  auto& c = *static_cast<Context*>(opaque);
  vfs::OpenFile* file = nullptr; vfs::OpenCleanup cleanup;
  Status status = vfs::allocate_open_file(kind, rights, cleanup, {}, file);
  if (status != Status::Ok) { return status; }
  ObjType type = kind == vfs::BindingKind::Directory ? ObjType::DIRECTORY :
      kind == vfs::BindingKind::File ? ObjType::FILE : ObjType::STAGING;
  int object = object_new(type, (int)file);
  if (object < 0) { discard(file); return (Status)object; }
  int handle = handle_reserve(c.owner, object, rights);
  if (handle < 0) { object_unref(object); return (Status)handle; }
  status = vfs::open_file_reservation(*file, (u32)handle, out);
  if (status != Status::Ok) { handle_cancel(c.owner, (u32)handle); }
  return status;
}
void cancel(void* opaque, vfs::ReservedOpen& out) {
  handle_cancel(static_cast<Context*>(opaque)->owner, out.handle); out = {};
}
void publish(void* opaque, vfs::ReservedOpen& out) {
  if (!vfs::publish_open_file(*(vfs::OpenFile*)out.token)) { panic("Publish open", out.handle, 0); }
  handle_publish(static_cast<Context*>(opaque)->owner, out.handle); out = {};
}
Status reserve_reclaim(void*, vfs::ReleaseFence*& out) {
  return object_reserve_reclaim(task::objectCleanupOwner(), out);
}
void finish_reclaim(void*, vfs::ReleaseFence* fence) { object_finish_reclaim(fence); }
}
int filesys_root_directory(Handle* owner, const char* path, u32 rights) {
  using namespace vfs;
  Status status = directory_rights(rights);
  if (status != Status::Ok) { return (int)status; }
  PathRef location;
  status = resolve(ResolveMode::KernelAbsolute, nullptr, {path, strlen(path)}, location);
  if (status != Status::Ok) { return (int)status; }
  filesys_adapter::Context context{owner, nullptr, nullptr}; ReservedOpen reserved;
  status = filesys_adapter::reserve(&context, BindingKind::Directory, rights, reserved);
  if (status == Status::Ok) { status = adopt_directory_authority(location, rights, *reserved.directory); }
  release(location);
  if (status != Status::Ok) {
    if (reserved.token) { filesys_adapter::cancel(&context, reserved); }
    return (int)status;
  }
  u32 handle = reserved.handle; filesys_adapter::publish(&context, reserved); return (int)handle;
}
int filesys_image_node(Handle* owner,u32 h,const char* relative,vfs::NodeRef& out,vfs::WorkingDirectory* cwd) {
  using namespace vfs;
  Object* object=handle_get(owner,h,ObjType::DIRECTORY,FS_LOOKUP|FS_EXECUTE);
  if(!object){return S_BADHANDLE;}
  ++object->refs;
  RequestBinding binding; AuthorityContext authority; PathRef file;
  Status s=open_file_binding(*(OpenFile*)object->value,owner[(h&255)-1].rights,object,binding);
  if(s==Status::Ok){s=authority_context(*binding.directory,binding.rights,authority);}
  auto* snapshot = share_cwd(cwd);
  if(s==Status::Ok){s=authority_resolve(authority,{relative,strlen(relative),snapshot},FS_EXECUTE,file);}
  drop_cwd(snapshot);
  NodeStat stat{};if(s==Status::Ok){s=vfs::stat(file.node,stat);}
  if(s==Status::Ok&&stat.kind!=NodeKind::Regular){s=stat.kind==NodeKind::Directory?Status::IsDirectory:Status::NotSupported;}
  if(s==Status::Ok){s=retain(file.node,out);}
  release(file);object_unref((int)(object-objects));return (int)s;
}
static int grant_directory(Handle* owner,u32 caps,const char* path,u32 rights) {
  using namespace vfs;
  Status s=directory_rights(rights);if(s!=Status::Ok){return (int)s;}
  if(rights&FS_EXECUTE){return S_DENIED;}
  const char* base=nullptr;u32 length=0;
  const char* bases[]={"/boot","/home/user"};
  for(const char* candidate:bases) {
    u32 n=strlen(candidate),i=0;while(i<n&&path[i]==candidate[i]){++i;}
    if(i==n&&(!path[i]||path[i]=='/')){base=candidate;length=n;break;}
  }
  if(!base){return S_DENIED;}
  const bool home=length==10;
  if((rights&(FS_WRITE|FS_CREATE|FS_REMOVE|FS_COMMIT))&&(!home||!(caps&CAP_HOME))){return S_DENIED;}
  PathRef anchor,location;s=resolve(ResolveMode::KernelAbsolute,nullptr,{base,length},anchor);
  const char* suffix=path+length;if(*suffix=='/'){++suffix;}if(!*suffix){suffix=".";}
  if(s==Status::Ok){s=resolve(ResolveMode::Beneath,&anchor,{suffix,strlen(suffix)},location);}
  release(anchor);if(s!=Status::Ok){return (int)s;}
  filesys_adapter::Context context{owner,nullptr,nullptr};ReservedOpen reserved;
  s=filesys_adapter::reserve(&context,BindingKind::Directory,rights,reserved);
  if(s==Status::Ok){s=adopt_directory_authority(location,rights,*reserved.directory);}release(location);
  if(s!=Status::Ok){if(reserved.token){filesys_adapter::cancel(&context,reserved);}return (int)s;}
  u32 handle=reserved.handle;filesys_adapter::publish(&context,reserved);return (int)handle;
}
int filesys_call(Handle* owner, vfs::WorkingDirectory* cwd, u32 root, u32 boot, u32 caps, u32 call, u32 a, u32 b, u32 c, u32* user_pd) {
  if (call == SYS_DIR_GRANT) {
    if(c){return S_INVALID;}
    char* path=(char*)kmalloc(vfs::PathBytes);if(!path){return S_NOMEM;}
    int result=copy_string_from_user(user_pd,path,a,vfs::PathBytes);
    if(!result){result=grant_directory(owner,caps,path,b);}kfree(path);return result;
  }
  filesys_adapter::Context context{owner, user_pd, nullptr};
  if (call == SYS_RENAME_AT || ((call == SYS_OPEN_AT || call == SYS_REMOVE_AT || call == SYS_FILE_STAGE) && a == FS_AT_CWD)) {
    context.cwd = vfs::share_cwd(cwd);
    context.root = root; context.boot = boot;
  }
  RenameSpec rename{};
  u32 handle = a;
  if (call == SYS_RENAME_AT) {
    if (b != sizeof(rename) || c) { return S_INVALID; }
    UACCESS_TRY(copy_from_user(user_pd, &rename, a, sizeof(rename)));
    context.rename = &rename; handle = rename.source_dir;
    if (handle != FS_AT_CWD) { vfs::drop_cwd(context.cwd); }
    if ((handle == FS_AT_CWD) != (rename.target_dir == FS_AT_CWD)) { return S_INVALID; }
    Object* source = handle_get(owner, handle, ObjType::DIRECTORY, 0);
    Object* target = handle_get(owner, rename.target_dir, ObjType::DIRECTORY, 0);
    if (handle != FS_AT_CWD && (!source || !target)) { return S_BADHANDLE; }
  }
  if (handle == FS_AT_CWD && !context.cwd) { return S_BADHANDLE; }
  if (handle != FS_AT_CWD && !file_object(owner, handle)) { return S_BADHANDLE; }
  vfs::RequestInput input{}; vfs::RequestLayout layout;
  vfs::Status status = vfs::file_request(call, a, b, c, input, layout);
  if (status != vfs::Status::Ok) { return (int)status; }
  if (layout == vfs::RequestLayout::Legacy) { return S_NOTSUPPORTED; }

  const vfs::RequestAdapter adapter{&context, filesys_adapter::prepare, filesys_adapter::copy_path,
    filesys_adapter::decode, filesys_adapter::encode, filesys_adapter::acquire, filesys_adapter::drop,
    filesys_adapter::reserve, filesys_adapter::cancel, filesys_adapter::publish,
    filesys_adapter::reserve_reclaim, filesys_adapter::finish_reclaim};
  return vfs::file_result(input.kind, vfs::execute_request(input, adapter));
}
