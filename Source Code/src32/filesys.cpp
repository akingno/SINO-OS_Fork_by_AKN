/* Directory objects route to legacy RAM/snapshots or the mounted VFS executor.
   Legacy RAM reads do not sleep; ext2 requests may wait for block I/O. */
#include "filesys.h"
#include "task/task.h"
#include "mm/uaccess.h"
#include "vfs/legacy.h"
#include "vfs/legacy_lock.h"
#include "vfs/authority.h"
#include "vfs/abi.h"
#include "vfs/open_file.h"
#include "panic.h"
#include "storage.h"
#include "lib/kstring.h"
#include "mm/kmalloc.h"
#include "mm/page.h"
#include "mm/maintenance.h"

static constexpr u32 LegacyFileTag = 0x4c454741u;
typedef struct {
  u32 legacy_tag;
  int node, parent;
  u32 generation, parent_generation, expected_generation, expected_revision;
  u32 size, published, revision, durable, commit_generation;
  char name[VFS_NAME];
  u8* pages[VFS_PAGES];
} FileObject;

// OpenFile begins with BindingKind (0..2); the transitional tag lives only here.
static bool legacy_value(int pointer) {
  u32 tag; memcpy(&tag, (const void*)pointer, sizeof(tag)); return tag == LegacyFileTag;
}
static Object* file_object(Handle* owner, u32 h) {
  const ObjType types[] = {ObjType::DIRECTORY, ObjType::FILE, ObjType::STAGING};
  for (auto type : types) {
    Object* object = handle_get(owner, h, type, 0); if (object) { return object; }
  }
  return nullptr;
}
static FileObject* value(Object* o) { return (FileObject*)o->value; }
static int live(int n, u32 generation) {
  return n >= 0 && n < VFS_NODES && nodes[n].used && vfs_generation[n] == generation;
}

static FileObject* get(Handle* owner, u32 h, ObjType type, u32 rights) {
  Object* o = handle_get(owner, h, type, rights);
  if (!o || !legacy_value(o->value)) { return 0; }
  FileObject* f = value(o);
  if (f->node >= 0 && !live(f->node, f->generation)) return 0;
  if (type == ObjType::STAGING && !live(f->parent, f->parent_generation)) return 0;
  return f;
}
void filesys_close(int pointer) {
  if (!legacy_value(pointer)) { vfs::close_open_file((vfs::OpenFile*)pointer); return; }
  FileObject* f = (FileObject*)pointer;
  if (f->node >= 0 && live(f->node, f->generation)) { object_cleanup_charge(mm::MaintenanceWork::Reference); vfs_refs[f->node]--; }
  if (f->parent >= 0 && live(f->parent, f->parent_generation)) { object_cleanup_charge(mm::MaintenanceWork::Reference); vfs_refs[f->parent]--; }
}
bool filesys_release_step(int pointer, u32& cursor, mm::MaintenanceBudget& budget, vfs::ReleaseFence** waiting) {
  if (waiting) { *waiting = nullptr; }
  if (!legacy_value(pointer)) {
    auto* file = (vfs::OpenFile*)pointer; vfs::Status error;
    return vfs::release_open_file_step(file, cursor, budget, error, waiting);
  }
  FileObject* f = (FileObject*)pointer;
  while (cursor < VFS_PAGES) {
    if (!budget.available(2)) { return false; }
    budget.take(mm::MaintenanceWork::Validate);
    if (f->pages[cursor]) { budget.take(mm::MaintenanceWork::Unmap); kpage_free(f->pages[cursor]); f->pages[cursor] = nullptr; }
    ++cursor;
  }
  if (!budget.take(mm::MaintenanceWork::Unmap)) { return false; }
  kfree(f); return true;
}
/* Reserve resources before a create/truncate can become visible. */
static int reserve(Handle* owner, ObjType type, u32 rights, FileObject** out) {
  auto* f = static_cast<FileObject*>(kzalloc(sizeof(FileObject)));
  if (!f) return S_NOMEM;
  f->legacy_tag = LegacyFileTag;
  f->node = f->parent = -1;
  int object = object_new(type, (int)f);
  if (object < 0) { kfree(f); return object; }
  int h = handle_open(owner, object, rights);
  if (h < 0) { object_unref(object); return h; }
  *out = f;
  return h;
}
static void bind(FileObject* f, int n) {
  f->node = n; f->generation = vfs_generation[n]; vfs_refs[n]++;
}
int filesys_acquire_directory(Handle* owner, u32 h, u32 rights) {
  vfs::Status status = vfs::directory_rights(rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* directory = handle_get(owner, h, ObjType::DIRECTORY, 0);
  if (!directory) { return S_BADHANDLE; }
  if (legacy_value(directory->value)) {
    if (!get(owner, h, ObjType::DIRECTORY, 0)) { return S_BADHANDLE; }
  } else {
    vfs::RequestBinding binding;
    status = vfs::open_file_binding(*(vfs::OpenFile*)directory->value, owner[(h & 255)-1].rights, directory, binding);
    if (status != vfs::Status::Ok) { return (int)status; }
  }
  // get validated this exact slot/cookie/type/lifetime; kernel work is serial.
  status = vfs::delegation_rights(owner[(h & 255) - 1].rights, rights);
  if (status != vfs::Status::Ok) { return (int)status; }
  Object* o = handle_get(owner, h, ObjType::DIRECTORY, 0);
  o->refs++;
  return (int)(o - objects);
}

/* Resolve against this handle only. No global cwd, drive aliases or symlinks.
   A '..' above the anchor is denied even if a later component reenters it. */
static int resolve(int root, const char* path, int missing, int* parent, char* name) {
  if (!path[0] || path[0] == '/') return S_INVALID;
  int n = root;
  u32 pos = 0;
  name[0] = 0; *parent = root;
  while (path[pos]) {
    while (path[pos] == '/') pos++;
    if (!path[pos]) break;
    if (!nodes[n].dir) return S_INVALID;
    char part[VFS_NAME]; u32 count = 0;
    while (path[pos] && path[pos] != '/') {
      u8 ch = (u8)path[pos++];
      if (ch < 32 || ch == 127 || ch == '\\' || ch == ':') return S_INVALID;
      if (count >= VFS_NAME - 1) return S_LIMIT;
      part[count++] = (char)ch;
    }
    part[count] = 0;
    if (streq(part, ".")) continue;
    if (streq(part, "..")) {
      if (n == root) return S_DENIED;
      n = nodes[n].parent; continue;
    }
    *parent = n; memcpy(name, part, count + 1);
    int child = vfs_child(n, part);
    if (child < 0) {
      /* A trailing slash still requires a real directory. */
      return missing && !path[pos] ? S_NOTFOUND : S_INVALID;
    }
    n = child;
  }
  if (path[pos - 1] == '/' && !nodes[n].dir) return S_INVALID;
  return n;
}
static int fullpath(int parent, const char* name, char* out) {
  vfs_path(parent, out);
  u32 size = strlen(out), length = strlen(name);
  if (size + (parent != 0) + length >= VFS_PATH) return S_LIMIT;
  if (parent) out[size++] = '/';
  memcpy(out + size, name, length + 1);
  return 0;
}
static int grant(Handle* owner, u32 caps, const char* path, u32 rights) {
  if (path[0] != '/' || !rights || (rights & ~FS_RIGHTS)) return S_INVALID;
  if (rights & FS_EXECUTE) { return S_DENIED; }
  int n = vfs_lookup(path);
  if (n < 0) return S_NOTFOUND;
  if (!nodes[n].dir) return S_INVALID;
  if (rights & (FS_WRITE | FS_CREATE | FS_REMOVE | FS_COMMIT)) {
    int home = vfs_lookup("/home/user");
    if (!(caps & CAP_HOME) || (n != home && !storage_tracks_node(n)) ||
        nodes[n].readonly) return S_DENIED;
  }
  FileObject* f;
  int h = reserve(owner, ObjType::DIRECTORY, rights, &f);
  if (h >= 0) bind(f, n);
  return h;
}
int filesys_executable(Handle* owner, u32 directory, const char* relative, char* absolute) {
  FileObject* root = get(owner, directory, ObjType::DIRECTORY, FS_LOOKUP | FS_EXECUTE);
  if (!root) { return S_BADHANDLE; }
  int parent; char name[VFS_NAME];
  int node = resolve(root->node, relative, 1, &parent, name);
  if (node < 0) { return node; }
  if (nodes[node].dir) { return S_ISDIR; }
  vfs_path(node, absolute);
  return S_OK;
}
int filesys_boot_execute(Handle* owner) {
#ifdef SINO_EXT2_CANDIDATE
  return filesys_root_directory(owner,"/boot",FS_READ|FS_LOOKUP|FS_ENUM|FS_EXECUTE|FS_DELEGATE);
#else
  int node = vfs_lookup("/boot");
  if (node < 0) { return S_NOTFOUND; }
  FileObject* f;
  int h = reserve(owner, ObjType::DIRECTORY, FS_READ | FS_LOOKUP | FS_ENUM | FS_EXECUTE | FS_DELEGATE, &f);
  if (h >= 0) { bind(f, node); }
  return h;
#endif
}
static int open_at(Handle* owner, u32 h, const char* path, const OpenRequest* r) {
  if (!r->rights || (r->rights & ~FS_RIGHTS) || (r->flags & ~15u) ||
      ((r->flags & OPEN_EXCLUSIVE) && !(r->flags & OPEN_CREATE))) return S_INVALID;
  int dir = (r->flags & OPEN_DIRECTORY) != 0;
  if ((!dir && (r->rights & ~(FS_READ | FS_WRITE))) ||
      ((r->flags & OPEN_TRUNCATE) && (dir || !(r->rights & FS_WRITE)))) return S_INVALID;
  u32 need = FS_LOOKUP | r->rights;
  if (r->flags & OPEN_CREATE) need |= FS_CREATE;
  FileObject* root = get(owner, h, ObjType::DIRECTORY, need);
  if (!root) return S_BADHANDLE;
  legacy::VolumeScope volume(r->flags & (OPEN_CREATE | OPEN_TRUNCATE));
  if (!volume) return S_CLOSED;
  root = get(owner, h, ObjType::DIRECTORY, need);
  if (!root) return S_BADHANDLE;
  int parent; char name[VFS_NAME], absolute[VFS_PATH];
  int n = resolve(root->node, path, 1, &parent, name);
  if (n < 0 && n != S_NOTFOUND) return n;
  if (n == S_NOTFOUND && !(r->flags & OPEN_CREATE)) return S_NOTFOUND;
  if (n >= 0 && (r->flags & OPEN_EXCLUSIVE)) return S_EXISTS;
  if (n >= 0 && nodes[n].dir != dir) return S_INVALID;
  if ((n >= 0 ? nodes[n].readonly : nodes[parent].readonly) &&
      ((r->rights & (FS_WRITE | FS_CREATE | FS_REMOVE | FS_COMMIT)) ||
       (n < 0) || (r->flags & OPEN_TRUNCATE))) return S_DENIED;
  int status = fullpath(parent, name, absolute);
  if (n < 0 && status) return status;
  FileObject* f;
  int result = reserve(owner, dir ? ObjType::DIRECTORY : ObjType::FILE, r->rights, &f);
  if (result < 0) return result;
  int created = n < 0;
  if (n < 0) {
    n = vfs_create(absolute, dir, 0);
    if (n < 0) { handle_close(owner, (u32)result); return S_LIMIT; }
  }
  if (!created && (r->flags & OPEN_TRUNCATE) && vfs_write(n, 0, 0, 0) < 0) {
    handle_close(owner, (u32)result); return S_LIMIT;
  }
  bind(f, n);
  return result;
}
static int stat(Handle* owner, u32 h, FileStat* out) {
  Object* o = handle_get(owner, h, ObjType::FILE, 0);
  if (!o) o = handle_get(owner, h, ObjType::DIRECTORY, 0);
  if (!o) o = handle_get(owner, h, ObjType::STAGING, 0);
  if (!o || !get(owner, h, o->type, 0)) return S_BADHANDLE;
  FileObject* f = value(o);
  if (o->type == ObjType::STAGING && !f->published) {
    *out = (FileStat){sizeof(*out), 1, FILE_STAGING, f->size, 0, 0, 0, 0};
  } else {
    Node* n = &nodes[f->node];
    *out = (FileStat){sizeof(*out), 1, n->dir ? FILE_DIRECTORY : FILE_REGULAR,
                     n->size, f->generation, vfs_revision[f->node], (u32)n->readonly, 0};
  }
  return 0;
}
static int dir_read(Handle* owner, u32 h, DirPage* page) {
  FileObject* f = get(owner, h, ObjType::DIRECTORY, FS_ENUM);
  if (!f) return S_BADHANDLE;
  if (!page->capacity || page->capacity > VFS_NODES || page->cursor > VFS_NODES ||
      (!page->version && page->cursor)) return S_INVALID;
  if (page->version && page->version != vfs_revision[f->node]) return S_CHANGED;
  page->version = vfs_revision[f->node]; page->count = 0;
  u32 i = page->cursor;
  for (; i < VFS_NODES; i++) {
    if (!nodes[i].used || i == 0 || nodes[i].parent != f->node) continue;
    if (page->count == page->capacity) break;
    DirEntry entry; memset(&entry, 0, sizeof(entry));
    memcpy(entry.name, nodes[i].name, strlen(nodes[i].name) + 1);
    entry.length = nodes[i].size; entry.dir = (u32)nodes[i].dir;
    entry.revision = vfs_revision[i];
    memcpy((DirEntry*)page->buffer + page->count++, &entry, sizeof(entry));
  }
  page->cursor = i; page->done = i == VFS_NODES;
  return 0;
}
static int remove_at(Handle* owner, u32 h, const char* path, u32 directory) {
  if (directory > 1) return S_INVALID;
  if (!get(owner, h, ObjType::DIRECTORY, FS_LOOKUP | FS_REMOVE)) return S_BADHANDLE;
  legacy::VolumeScope volume; if (!volume) return S_CLOSED;
  FileObject* root = get(owner, h, ObjType::DIRECTORY, FS_LOOKUP | FS_REMOVE);
  if (!root) return S_BADHANDLE;
  int parent; char name[VFS_NAME], absolute[VFS_PATH];
  int n = resolve(root->node, path, 1, &parent, name);
  if (n < 0) return n;
  if (vfs_busy(n)) return S_BUSY;
  if (nodes[n].readonly || nodes[n].pinned) return S_DENIED;
  if (nodes[n].dir != (int)directory) return S_INVALID;
  vfs_path(n, absolute);
  if (vfs_remove(absolute, (int)directory) < 0) return S_BUSY;
  return 0;
}
static int rename_at(Handle* owner, u32 sh, const char* source, u32 dh, const char* dest) {
  if (!get(owner, sh, ObjType::DIRECTORY, FS_LOOKUP | FS_REMOVE) ||
      !get(owner, dh, ObjType::DIRECTORY, FS_LOOKUP | FS_CREATE)) return S_BADHANDLE;
  legacy::VolumeScope volume; if (!volume) return S_CLOSED;
  FileObject* s = get(owner, sh, ObjType::DIRECTORY, FS_LOOKUP | FS_REMOVE);
  FileObject* d = get(owner, dh, ObjType::DIRECTORY, FS_LOOKUP | FS_CREATE);
  if (!s || !d) return S_BADHANDLE;
  int sp, dp; char sn[VFS_NAME], dn[VFS_NAME], from[VFS_PATH], to[VFS_PATH];
  int n = resolve(s->node, source, 1, &sp, sn);
  if (n < 0) return n;
  if (vfs_busy(n)) return S_BUSY;
  if (nodes[n].readonly || nodes[n].pinned) return S_DENIED;
  int target = resolve(d->node, dest, 1, &dp, dn);
  if (target >= 0) return S_EXISTS; /* Exact destination, unlike legacy mv. */
  if (target != S_NOTFOUND) return target;
  if (nodes[dp].readonly) return S_DENIED;
  int status = fullpath(dp, dn, to);
  if (status) return status;
  vfs_path(n, from);
  if (vfs_move(from, to) < 0) return S_INVALID;
  return 0;
}
static int stage(Handle* owner, u32 h, const char* path, u32 revision) {
  u32 need = FS_LOOKUP | FS_CREATE | FS_WRITE;
  FileObject* root = get(owner, h, ObjType::DIRECTORY, need);
  if (!root) return S_BADHANDLE;
  int parent; char name[VFS_NAME], absolute[VFS_PATH];
  int n = resolve(root->node, path, 1, &parent, name);
  if (n < 0 && n != S_NOTFOUND) return n;
  if ((n < 0 && revision) || (n >= 0 && vfs_revision[n] != revision)) return S_CHANGED;
  if (n >= 0 && nodes[n].dir) return S_INVALID;
  if (n >= 0 && (nodes[n].readonly || nodes[n].pinned)) return S_DENIED;
  if (nodes[parent].readonly) return S_DENIED;
  int status = fullpath(parent, name, absolute);
  if (status || !name[0]) return status ? status : S_INVALID;
  u32 rights = FS_READ | FS_WRITE;
  if (handle_get(owner, h, ObjType::DIRECTORY, FS_COMMIT)) rights |= FS_COMMIT;
  FileObject* f;
  int result = reserve(owner, ObjType::STAGING, rights, &f);
  if (result < 0) return result;
  f->parent = parent; f->parent_generation = vfs_generation[parent]; vfs_refs[parent]++;
  f->expected_generation = n >= 0 ? vfs_generation[n] : 0;
  f->expected_revision = revision;
  memcpy(f->name, name, strlen(name) + 1);
  return result;
}
static int finish(Handle* owner, u32 h, int commit, CommitInfo* out) {
  if (!get(owner, h, ObjType::STAGING, commit ? FS_COMMIT : FS_WRITE)) return S_BADHANDLE;
  legacy::VolumeScope volume; if (!volume) return S_CLOSED;
  FileObject* f = get(owner, h, ObjType::STAGING, commit ? FS_COMMIT : FS_WRITE);
  if (!f) return S_BADHANDLE;
  Object* pinned = handle_get(owner, h, ObjType::STAGING, commit ? FS_COMMIT : FS_WRITE);
  ++pinned->refs;
  struct Pin { int index; ~Pin() { object_unref(index); } } pin{(int)(pinned - objects)};
  int status = 0;
  if (!commit && !f->published) {
    int n;
    status = vfs_publish(f->parent, f->name, f->expected_generation,
                          f->expected_revision, f->pages, f->size, &n);
    if (!status) {
      bind(f, n); f->published = 1; f->revision = vfs_revision[n];
    }
  }
  if (!status && !f->published) status = S_AGAIN;
  if (!status && vfs_revision[f->node] != f->revision) status = S_CHANGED;
  if (!status && commit && !f->durable) {
    if (!storage_tracks_node(f->node)) status = S_DENIED;
    else if (!storage_sync()) status = S_IO;
    else { f->durable = 1; f->commit_generation = storage_generation; }
  }
  *out = (CommitInfo){sizeof(*out), 1, f->published, f->revision,
                       f->durable, f->commit_generation, status, 0};
  return status;
}

int filesys_workspace(Handle* owner) {
#ifdef SINO_EXT2_CANDIDATE
  return filesys_root_directory(owner,"/home/user",FS_WORKSPACE_RIGHTS);
#else
  return grant(owner,CAP_HOME,"/home/user",FS_WORKSPACE_RIGHTS);
#endif
}
static int legacy_call(Handle* owner, u32 caps, u32 call, u32 a, u32 b, u32 c,
                 u32* user_pd, const RenameSpec* rename_snapshot) {
  char path[VFS_PATH];
  switch (call) {
    case SYS_DIRECTORY_COMMIT: {
      if (c < sizeof(CommitInfo)) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(CommitInfo), UserAccess::WRITE));
      FileObject* f=get(owner,a,ObjType::DIRECTORY,FS_COMMIT);
      if(!f)return S_BADHANDLE;
      int home=vfs_lookup("/home/user");
      if(f->node!=home && !storage_tracks_node(f->node))return S_DENIED;
      int status;
      {
        legacy::VolumeScope volume; if (!volume) return S_CLOSED;
        f=get(owner,a,ObjType::DIRECTORY,FS_COMMIT);
        if (!f) return S_BADHANDLE;
        status=storage_sync()?0:S_IO;
      }
      CommitInfo report={sizeof(report),1,0,0,status==0,status==0?storage_generation:0,status,0};
      UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(report), UserAccess::WRITE));
      memcpy((void*)b,&report,sizeof(report));return status;
    }
    case SYS_DIR_GRANT:
      if (c) return S_INVALID;
      UACCESS_TRY(copy_string_from_user(user_pd, path, a, sizeof(path)));
      return grant(owner, caps, path, b);
    case SYS_OPEN_AT: {
      if (c != sizeof(OpenRequest)) return S_INVALID;
      OpenRequest request;
      UACCESS_TRY(copy_from_user(user_pd, &request, b, sizeof(request)));
      UACCESS_TRY(copy_string_from_user(user_pd, path, request.path, sizeof(path)));
      return open_at(owner, a, path, &request);
    }
    case SYS_FILE_READ_AT:
    case SYS_FILE_WRITE_AT: {
      if (c != sizeof(FileIo)) return S_INVALID;
      FileIo io;
      UACCESS_TRY(copy_from_user(user_pd, &io, b, sizeof(io)));
      int read = call == SYS_FILE_READ_AT;
      if (io.offset > MAX_FILE || io.bytes > MAX_FILE - io.offset) return S_INVALID;
      if (!get(owner, a, ObjType::FILE, read ? FS_READ : FS_WRITE) &&
          !get(owner, a, ObjType::STAGING, read ? FS_READ : FS_WRITE)) return S_BADHANDLE;
      for (;;) {
      if (io.bytes) UACCESS_TRY(uaccess_prepare(user_pd, io.buffer, io.bytes, (read) ? UserAccess::WRITE : UserAccess::READ));
      legacy::VolumeScope volume(!read); if (!volume) return S_CLOSED;
      if (io.bytes) {
        const int status = uaccess_resident(user_pd, io.buffer, io.bytes, read ? UserAccess::WRITE : UserAccess::READ);
        if (status == S_AGAIN) continue;
        if (status) return status;
      }
      FileObject* f = get(owner, a, ObjType::FILE, read ? FS_READ : FS_WRITE);
      if (f) {
        int result = read ? vfs_read_at(f->node, io.offset, (u8*)io.buffer, io.bytes)
                          : vfs_write_at(f->node, io.offset, (const u8*)io.buffer, io.bytes);
        return result;
      }
      f = get(owner, a, ObjType::STAGING, read ? FS_READ : FS_WRITE);
      if (!f) return S_BADHANDLE;
      if (f->published) return S_BUSY;
      if (!read) return vfs_buffer_write(f->pages, &f->size, io.offset, (const u8*)io.buffer, io.bytes);
      u32 length = io.offset >= f->size ? 0 : f->size - io.offset;
      if (length > io.bytes) length = io.bytes;
      for (u32 i = 0; i < length; i++)
        ((u8*)io.buffer)[i] = f->pages[(io.offset + i) / 4096][(io.offset + i) % 4096];
      return (int)length;
      }
    }
    case SYS_FILE_STAT: {
      if (c < sizeof(FileStat)) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(FileStat), UserAccess::WRITE));
      FileStat result; int status = stat(owner, a, &result);
      if (!status) memcpy((void*)b, &result, sizeof(result));
      return status;
    }
    case SYS_DIR_READ: {
      if (c != sizeof(DirPage)) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(DirPage), UserAccess::WRITE));
      DirPage page; memcpy(&page, (void*)b, sizeof(page));
      if (!page.capacity || page.capacity > VFS_NODES) return S_INVALID;
      for (;;) {
        const u32 epoch = task::userAccessEpoch();
        UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(DirPage), UserAccess::WRITE));
        UACCESS_TRY(uaccess_prepare(user_pd, page.buffer, page.capacity * sizeof(DirEntry), UserAccess::WRITE));
        if (epoch == task::userAccessEpoch()) { break; }
      }
      /* Keep response header separate from the entry buffer. */
      if (page.buffer < b + sizeof(DirPage) && b < page.buffer + page.capacity * sizeof(DirEntry))
        return S_INVALID;
      int status = dir_read(owner, a, &page);
      if (!status) memcpy((void*)b, &page, sizeof(page));
      return status;
    }
    case SYS_REMOVE_AT:
      UACCESS_TRY(copy_string_from_user(user_pd, path, b, sizeof(path)));
      return remove_at(owner, a, path, c);
    case SYS_RENAME_AT: {
      if (b != sizeof(RenameSpec) || c) return S_INVALID;
      RenameSpec spec = *rename_snapshot;
      char dest[VFS_PATH];
      UACCESS_TRY(copy_string_from_user(user_pd, path, spec.source_path, sizeof(path)));
      UACCESS_TRY(copy_string_from_user(user_pd, dest, spec.target_path, sizeof(dest)));
      return rename_at(owner, spec.source_dir, path, spec.target_dir, dest);
    }
    case SYS_FILE_STAGE: {
      if (c != sizeof(StageSpec)) return S_INVALID;
      StageSpec spec;
      UACCESS_TRY(copy_from_user(user_pd, &spec, b, sizeof(spec)));
      UACCESS_TRY(copy_string_from_user(user_pd, path, spec.path, sizeof(path)));
      return stage(owner, a, path, spec.expected_revision);
    }
    case SYS_FILE_PUBLISH:
    case SYS_FILE_COMMIT: {
      if (c < sizeof(CommitInfo)) return S_INVALID;
      UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(CommitInfo), UserAccess::WRITE));
      CommitInfo result = {};
      int status = finish(owner, a, call == SYS_FILE_COMMIT, &result);
      if (status != S_BADHANDLE) {
        UACCESS_TRY(uaccess_prepare(user_pd, b, sizeof(result), UserAccess::WRITE));
        memcpy((void*)b, &result, sizeof(result));
      }
      return status;
    }
    default: return S_INVALID;
  }
}

// The production request adapter borrows the caller's active address space.
// Its only lifetime pins are references in the existing Object table.
namespace filesys_adapter {
using vfs::Status;
struct Context { Handle* owner; u32* pd; const RenameSpec* rename; };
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
      if (!ch) { --length; return Status::Ok; }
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
  Object* object = file_object(c.owner, handle);
  if (!object) { return Status::BadHandle; }
  if (legacy_value(object->value)) { return Status::CrossDevice; }
  Status status = vfs::open_file_binding(*(vfs::OpenFile*)object->value,
      c.owner[(handle & 255)-1].rights, object, out);
  if (status == Status::Ok) { ++object->refs; }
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
#ifdef SINO_EXT2_CANDIDATE
int filesys_image_node(Handle* owner,u32 h,const char* relative,vfs::NodeRef& out) {
  using namespace vfs;
  Object* object=handle_get(owner,h,ObjType::DIRECTORY,FS_LOOKUP|FS_EXECUTE);
  if(!object||legacy_value(object->value)){return S_BADHANDLE;}
  ++object->refs;
  RequestBinding binding; AuthorityContext authority; PathRef file;
  Status s=open_file_binding(*(OpenFile*)object->value,owner[(h&255)-1].rights,object,binding);
  if(s==Status::Ok){s=authority_context(*binding.directory,binding.rights,authority);}
  if(s==Status::Ok){s=authority_resolve(authority,{relative,strlen(relative)},FS_EXECUTE,file);}
  NodeStat stat{};if(s==Status::Ok){s=vfs::stat(file.node,stat);}
  if(s==Status::Ok&&stat.kind!=NodeKind::Regular){s=stat.kind==NodeKind::Directory?Status::IsDirectory:Status::NotSupported;}
  if(s==Status::Ok){s=retain(file.node,out);}
  release(file);object_unref((int)(object-objects));return (int)s;
}
static int candidate_grant(Handle* owner,u32 caps,const char* path,u32 rights) {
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
#endif
int filesys_call(Handle* owner, u32 caps, u32 call, u32 a, u32 b, u32 c, u32* user_pd) {
  if (call == SYS_DIR_GRANT) {
#ifdef SINO_EXT2_CANDIDATE
    if(c){return S_INVALID;}
    char* path=(char*)kmalloc(vfs::PathBytes);if(!path){return S_NOMEM;}
    int result=copy_string_from_user(user_pd,path,a,vfs::PathBytes);
    if(!result){result=candidate_grant(owner,caps,path,b);}kfree(path);return result;
#else
    return legacy_call(owner, caps, call, a, b, c, user_pd, nullptr);
#endif
  }
  RenameSpec rename{}; const RenameSpec* snapshot = nullptr;
  u32 handle = a;
  if (call == SYS_RENAME_AT) {
    if (b != sizeof(rename) || c) { return S_INVALID; }
    UACCESS_TRY(copy_from_user(user_pd, &rename, a, sizeof(rename)));
    snapshot = &rename; handle = rename.source_dir;
    Object* source = handle_get(owner, handle, ObjType::DIRECTORY, 0);
    Object* target = handle_get(owner, rename.target_dir, ObjType::DIRECTORY, 0);
    if (!source || !target) { return S_BADHANDLE; }
    if (legacy_value(source->value) != legacy_value(target->value)) { return S_CROSSDEV; }
  }
  Object* object = file_object(owner, handle);
  if (!object) { return S_BADHANDLE; }
  vfs::RequestInput input{}; vfs::RequestLayout layout;
  vfs::Status status = vfs::file_request(call, a, b, c, input, layout);
  if (legacy_value(object->value)) {
    // In particular, never prepare/write a legacy CommitInfo into a v2 header.
    if (status == vfs::Status::Ok && layout == vfs::RequestLayout::V2) { return S_NOTSUPPORTED; }
    return legacy_call(owner, caps, call, a, b, c, user_pd, snapshot);
  }
  if (status != vfs::Status::Ok) { return (int)status; }
  if (layout == vfs::RequestLayout::Legacy) { return S_NOTSUPPORTED; }
  filesys_adapter::Context context{owner, user_pd, snapshot};
  const vfs::RequestAdapter adapter{&context, filesys_adapter::prepare, filesys_adapter::copy_path,
    filesys_adapter::decode, filesys_adapter::encode, filesys_adapter::acquire, filesys_adapter::drop,
    filesys_adapter::reserve, filesys_adapter::cancel, filesys_adapter::publish,
    filesys_adapter::reserve_reclaim, filesys_adapter::finish_reclaim};
  return vfs::file_result(input.kind, vfs::execute_request(input, adapter));
}
