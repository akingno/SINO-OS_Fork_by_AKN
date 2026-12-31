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

static Object* file_object(HandleTable& owner, u32 h) {
  const ObjType types[] = {ObjType::DIRECTORY, ObjType::FILE, ObjType::STAGING};
  for (auto type : types) {
    Object* object = handle_get(owner, h, type, 0); if (object) { return object; }
  }
  return nullptr;
}
#if PAVONIS_REMOTE
#include "vfs/installed.h"
// Only the original console owner's trusted worker owns this unshared Stage.
// Hold the Object lease through every blocking verification and commit.
int filesys_install(HandleTable& owner, const InstallChange& a) {
  if (!a.stage) { return (int)vfs::installed::change(a.manifest,nullptr); }
  Object* o = handle_get(owner,a.stage,ObjType::STAGING,FS_WRITE|FS_COMMIT);
  if (!o) { return S_BADHANDLE; }
  vfs::RequestBinding binding;
  auto s = vfs::open_file_binding(*(vfs::OpenFile*)o->value,owner.rights(a.stage),o,binding);
  if (s != vfs::Status::Ok || !binding.staging) { return S_BADHANDLE; }
  ++o->refs;
  s = vfs::installed::change(a.manifest,binding.staging);
  object_unref(o-objects);
  return (int)s;
}
#endif
void filesys_close(int pointer) { vfs::close_open_file((vfs::OpenFile*)pointer); }
bool filesys_release_step(int pointer, u32& cursor, mm::MaintenanceBudget& budget, vfs::ReleaseFence** waiting) {
  vfs::Status error;
  auto* file = (vfs::OpenFile*)pointer;
  return vfs::release_open_file_step(file, cursor, budget, error, waiting);
}
int filesys_acquire_directory(HandleTable& owner, u32 h, u32 rights) {
  vfs::Status status = vfs::directory_rights(rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* directory = handle_get(owner, h, ObjType::DIRECTORY, 0);
  if (!directory) { return S_BADHANDLE; }
    vfs::RequestBinding binding;
    status = vfs::open_file_binding(*(vfs::OpenFile*)directory->value, owner.rights(h), directory, binding);
    if (status != vfs::Status::Ok) { return (int)status; }
  // The binding validated this exact slot/cookie/type/lifetime; kernel work is serial.
  status = vfs::delegation_rights(owner.rights(h), rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* o = handle_get(owner, h, ObjType::DIRECTORY, 0);
  o->refs++;
  return (int)(o - objects);
}

int filesys_pin_root(u32 index, u32 rights, vfs::WorkingDirectory*& cwd) {
  using namespace vfs;
  Object* object = &objects[index]; // RunData holds the already delegated directory.
  RequestBinding binding;
  AuthorityContext authority;
  PathRef root;
  auto status = open_file_binding(*(OpenFile*)object->value, rights, object, binding);
  if (status == Status::Ok) { status = authority_context(*binding.directory, rights, authority); }
  if (status == Status::Ok) { status = authority_resolve(authority, {".",1}, FS_LOOKUP, root); }
  if (status == Status::Ok) { status = pin_directory(root, PathView{".",1}, cwd); }
  release(root);
  return (int)status;
}

int filesys_chdir(vfs::WorkingDirectory*& cwd, u32* pd, u32 address) {
  if (!cwd) { return S_NOTFOUND; }
  auto* path = static_cast<char*>(kmalloc(vfs::PathBytes));
  if (!path) { return S_NOMEM; }
  int status = copy_string_from_user(pd, path, address, vfs::PathBytes);
  auto* base = vfs::share_cwd(cwd);
  vfs::WorkingDirectory* next = nullptr;
  if (!status) {
    status = (int)vfs::pin_directory(vfs::cwd_root(base), {path,strlen(path),base}, next);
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
  HandleTable& owner; u32* pd; const RenameSpec* rename;
  vfs::WorkingDirectory* cwd = nullptr;
  u32 root = 0;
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
        return Status::Ok;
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
  const bool use_cwd = handle == FS_AT_CWD && c.cwd;
  if (use_cwd) { handle = c.root; }
  Object* object = file_object(c.owner, handle);
  if (!object) { return Status::BadHandle; }
  Status status = vfs::open_file_binding(*(vfs::OpenFile*)object->value,
      c.owner.rights(handle), object, out);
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
namespace {
struct StreamStorage {};
}
void* operator new(decltype(sizeof(0)), void* storage, StreamStorage) noexcept { return storage; }
namespace {
struct SequentialFile {
  sync::Mutex mutex;
  u64 position;
  u32 mode;
  vfs::RequestBinding binding; // lease owns one reference to the underlying FILE
};
struct StreamRequest {
  Object* stream;
  void* buffer = nullptr;
  vfs::ReleaseFence* fence = nullptr;
  explicit StreamRequest(Object* object) : stream(object) { ++stream->refs; }
  ~StreamRequest() {
    if (fence) filesys_adapter::finish_reclaim(nullptr,fence);
    kfree(buffer);
    object_unref(stream-objects);
  }
};
}
int filesys_stream(HandleTable& owner, u32 file, u32 mode) {
  if (mode!=STREAM_MODE_READ && mode!=STREAM_MODE_WRITE && mode!=STREAM_MODE_APPEND) return S_INVALID;
  const u32 rights = mode==STREAM_MODE_READ ? FS_READ : FS_WRITE;
  Object* source = handle_get(owner,file,ObjType::FILE,rights);
  if (!source) return S_BADHANDLE;
  void* storage = kmalloc(sizeof(SequentialFile));
  if (!storage) return S_NOMEM;
  auto* stream = new(storage,StreamStorage{}) SequentialFile{};
  stream->mode = mode;
  auto rc = vfs::open_file_binding(*reinterpret_cast<vfs::OpenFile*>(source->value),rights,source,stream->binding);
  if (rc!=vfs::Status::Ok) { kfree(stream); return (int)rc; }
  int index = object_new(ObjType::FILE_STREAM,(int)stream);
  if (index<0) { kfree(stream); return index; }
  ++source->refs;
  int h = handle_open(owner,index,rights);
  if (h<0) object_unref(index);
  return h;
}
void filesys_stream_release(int pointer) {
  auto* stream = reinterpret_cast<SequentialFile*>(pointer);
  object_unref(static_cast<Object*>(stream->binding.lease)-objects);
  object_cleanup_charge(mm::MaintenanceWork::Unmap);
  kfree(stream);
}
int filesys_stream_ready(Object* object) {
  return reinterpret_cast<SequentialFile*>(object->value)->mode==STREAM_MODE_READ ? STREAM_READABLE : STREAM_WRITABLE;
}
int filesys_stream_info(Object* object, StreamInfo& info) {
  StreamRequest pin(object);
  auto& stream = *reinterpret_cast<SequentialFile*>(object->value);
  vfs::NodeStat s{};
  auto rc = vfs::stat(*stream.binding.file,s);
  if (rc!=vfs::Status::Ok) return (int)rc;
  info = {sizeof(info),1,STREAM_FILE,stream.mode,s.identity.mount_id,s.identity.object_key,s.size};
  return S_OK;
}
int filesys_stream_io(Object* object, bool reading, u32* pd, u32 address, u32 bytes) {
  if (bytes>FILE_V2_IO_MAX) return S_INVALID;
  if (!bytes) return 0;
  StreamRequest request(object);
  auto& stream = *reinterpret_cast<SequentialFile*>(object->value);
  const bool append = stream.mode==STREAM_MODE_APPEND;
  UACCESS_TRY(uaccess_prepare(pd,address,bytes,reading ? UserAccess::WRITE : UserAccess::READ));
  request.buffer = kmalloc(bytes);
  if (!request.buffer) return S_NOMEM;
  if (!reading) {
    memcpy(request.buffer,(void*)address,bytes);
    auto s = filesys_adapter::reserve_reclaim(nullptr,request.fence);
    if (s!=vfs::Status::Ok) return (int)s;
  }
  for (;;) {
    // Never wait for user memory with the position mutex held. A failed
    // delivery discards the old snapshot before another reader can advance.
    u32 retry = 0;
    {
      sync::Lock lock(stream.mutex);
      if (!lock) return S_CLOSED;
      auto result = vfs::execute_sequential(stream.binding,reading,append ? 0 : stream.position,
          request.buffer,bytes,append ? FILE_IO_APPEND : 0,request.fence);
      if (!result.bytes) return (int)result.status;
      if (reading) {
        int ready = uaccess_resident(pd,address,result.bytes,UserAccess::WRITE);
        if (ready==S_AGAIN) retry=result.bytes;
        else if (ready) return ready;
        else memcpy((void*)address,request.buffer,result.bytes);
      }
      if (!retry) {
        if (!append) stream.position += result.bytes;
        return (int)result.bytes;
      }
    }
    UACCESS_TRY(uaccess_prepare(pd,address,retry,UserAccess::WRITE));
  }
}
int filesys_root_directory(HandleTable& owner, const char* path, u32 rights) {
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
int filesys_image_node(HandleTable& owner,u32 h,const char* relative,vfs::NodeRef& out,vfs::WorkingDirectory* cwd) {
  using namespace vfs;
  Object* object=handle_get(owner,h,ObjType::DIRECTORY,FS_LOOKUP|FS_EXECUTE);
  if(!object){return S_BADHANDLE;}
  ++object->refs;
  RequestBinding binding; AuthorityContext authority; PathRef file;
  Status s=open_file_binding(*(OpenFile*)object->value,owner.rights(h),object,binding);
  if(s==Status::Ok){s=authority_context(*binding.directory,binding.rights,authority);}
  auto* snapshot = share_cwd(cwd);
  if(s==Status::Ok){s=authority_resolve(authority,{relative,strlen(relative),snapshot},FS_EXECUTE,file);}
  drop_cwd(snapshot);
  NodeStat stat{};if(s==Status::Ok){s=vfs::stat(file.node,stat);}
  if(s==Status::Ok&&stat.kind!=NodeKind::Regular){s=stat.kind==NodeKind::Directory?Status::IsDirectory:Status::NotSupported;}
  if(s==Status::Ok){s=retain(file.node,out);}
  release(file);object_unref((int)(object-objects));return (int)s;
}
static int grant_directory(HandleTable& owner,u32 caps,const char* path,u32 rights) {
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
int filesys_call(HandleTable& owner, vfs::WorkingDirectory* cwd, u32 root, u32 caps, u32 call, u32 a, u32 b, u32 c, u32* user_pd) {
  if (call == SYS_DIR_GRANT) {
    if(c){return S_INVALID;}
    char* path=(char*)kmalloc(vfs::PathBytes);if(!path){return S_NOMEM;}
    int result=copy_string_from_user(user_pd,path,a,vfs::PathBytes);
    if(!result){result=grant_directory(owner,caps,path,b);}kfree(path);return result;
  }
  filesys_adapter::Context context{owner, user_pd, nullptr};
  vfs::MutationStamp expected{};
  const bool conditional=call==SYS_FILE_CONDITION;
  if (conditional) {
    using namespace vfs;
    if (a==FS_AT_CWD) { return S_BADHANDLE; }
    if (c==sizeof(VolumeStamp)) {
      RequestBinding binding{};
      Status status=filesys_adapter::acquire(&context,a,binding);
      if (status!=Status::Ok) { return (int)status; }
      AuthorityContext authority;
      const NodeRef* node=nullptr;
      status=binding.directory ? authority_context(*binding.directory,binding.rights,authority) : Status::BadHandle;
      if (status==Status::Ok) { status=authority_node(authority,Operation::Lookup,node); }
      if (status==Status::Ok) { status=mutation_stamp(*node,expected); }
      filesys_adapter::drop(&context,binding);
      if (status!=Status::Ok) { return (int)status; }
      VolumeStamp stamp{expected.mount,expected.sequence};
      return copy_to_user(user_pd,b,&stamp,sizeof(stamp));
    }
    ConditionalFileRequest request{};
    if (c!=sizeof(request)) { return S_INVALID; }
    UACCESS_TRY(copy_from_user(user_pd,&request,b,sizeof(request)));
    if (request.reserved) { return S_INVALID; }
    call=request.operation;
    if (call!=SYS_OPEN_AT && call!=SYS_REMOVE_AT && call!=SYS_FILE_WRITE_AT &&
        call!=SYS_FILE_PUBLISH) { return S_INVALID; }
    expected={request.expected.mount,request.expected.sequence};
    b=request.arg;
    c=request.bytes;
  }
  if (call == SYS_RENAME_AT || ((call == SYS_OPEN_AT || call == SYS_REMOVE_AT || call == SYS_FILE_STAGE) && a == FS_AT_CWD)) {
    context.cwd = vfs::share_cwd(cwd);
    context.root = root;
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
    filesys_adapter::reserve_reclaim, filesys_adapter::finish_reclaim, conditional ? &expected : nullptr};
  return vfs::file_result(input.kind, vfs::execute_request(input, adapter));
}
