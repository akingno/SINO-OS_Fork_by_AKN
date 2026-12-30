#pragma once
#include "fs_client.h"

// Read-only depth-first traversal. No operation changes cwd or reopens a
// closed frame by name. Entries, paths and handles are borrowed for one call.
namespace pavonis::walk {
enum class Event : u8 { Enter, Entry, Leave, Pruned, Error, Cancel };
enum class Action : u8 { Continue, Prune, Stop };
struct Visit {
  Event event;
  const char* path;
  const char* name;
  u32 depth;
  int directory; // current directory on Enter/Leave, parent on Entry
  int error;
  DirectoryKindV2 kind=DirectoryKindV2::Unknown;
};
struct Frame {
  u64 mount, key, change, cookie;
  int handle;
  u32 length, name;
  bool incomplete;
};
struct Workspace {
  // Each additional level needs at least a slash and one byte.
  Frame stack[FILE_V2_PATH_BYTES/2+1];
  char path[FILE_V2_PATH_BYTES];
  char lookup[FILE_V2_PATH_BYTES];
  u8 page[4096];
};

template<class Client,class Callback>
int tree(Client& files,int root,const char* cwd,const char* start,Workspace& w,Callback visit) {
  using namespace directory_v2;
  u32 count=0, length=0, name=0;
  int first=S_OK;
  bool canceled=false;
  Reader reader;
  auto error=[&](int rc,const char* path,const char* component) {
    if (!first) { first=rc; }
    if (count) { w.stack[count-1].incomplete=true; }
    canceled=canceled || visit(Visit{Event::Error,path,component,count,0,rc})==Action::Stop;
  };
  int rc=fs_client::path_length(start,length);
  if (rc || !length) {
    error(rc ? rc : S_INVALID,start,start);
    return first;
  }
  while (length>1 && start[length-1]=='/') { --length; }
  fs_client::copy(w.path,start,length);
  w.path[length]=0;
  for (u32 i=0;i+1<length;++i) { if (start[i]=='/') { name=i+1; } }
  constexpr u32 rights=FS_READ|FS_LOOKUP|FS_ENUM;
  auto open=[&](const char* path,FileStatV2& stat) {
    int status=fs_client::join_path(cwd,path,w.lookup,sizeof(w.lookup));
    if (status) { return status; }
    int h=files.open(root,w.lookup,rights,OPEN_DIRECTORY);
    if (h<=0) { return h ? h : S_CORRUPT; }
    status=files.stat(h,&stat);
    if (status) { files.close(h); return status; }
    return h;
  };
  auto current=[&](const Frame& frame) -> int {
    // Compare against a live pin. A numeric inode alone cannot prove identity.
    FileStatV2 st{};
    int check=open(w.path,st);
    if (check<0) { return check; }
    int closed=files.close(check);
    if (closed) { return closed; }
    return st.mount_id==frame.mount && st.object_key==frame.key && st.change==frame.change
        ? S_OK : S_CHANGED;
  };
  auto enter=[&](DirectoryKindV2 kind) {
    FileStatV2 st{};
    int h=open(count ? w.path : start,st);
    if (h==S_NOTDIR && kind==DirectoryKindV2::Unknown) {
      int file=files.open(root,w.lookup,FS_READ);
      if (file<=0) { error(file ? file : S_CORRUPT,w.path,w.path+name); return; }
      int closed=files.close(file);
      if (closed) { error(closed,w.path,w.path+name); return; }
      canceled=visit(Visit{Event::Entry,w.path,w.path+name,count,count?w.stack[count-1].handle:root,0,DirectoryKindV2::Regular})==Action::Stop;
      return;
    }
    if (h<0) { error(h,w.path,w.path+name); return; }
    for (u32 i=0;i<count;++i) {
      if (st.mount_id==w.stack[i].mount && st.object_key==w.stack[i].key) {
        files.close(h);
        error(S_CORRUPT,w.path,w.path+name);
        return;
      }
    }
    Visit item{Event::Enter,w.path,w.path+name,count,h,0};
    const auto action=visit(item);
    if (action==Action::Prune) {
      item.event=Event::Pruned;
      canceled=visit(item)==Action::Stop;
      int closed=files.close(h);
      if (closed) { error(closed,w.path,w.path+name); }
      return;
    }
    w.stack[count++]={st.mount_id,st.object_key,st.change,0,h,length,name,false};
    reader.reset();
    canceled=action==Action::Stop;
  };
  enter(DirectoryKindV2::Unknown);
  while (count) {
    auto& frame=w.stack[count-1];
    w.path[frame.length]=0;
    EntryView entry{};
    bool present=false;
    rc=canceled ? S_OK : reader.next(files,frame.handle,w.page,sizeof(w.page),entry,present);
    if (rc) { error(rc,w.path,w.path+frame.name); }
    if (present) {
      if (special(entry.name)) { continue; }
      name=frame.length+(w.path[frame.length-1]!='/' ? 1u : 0u);
      length=name+entry.name_bytes;
      if (length>=sizeof(w.path)) { error(S_NAMETOOLONG,w.path,entry.name); continue; }
      if (name>frame.length) { w.path[frame.length]='/'; }
      fs_client::copy(w.path+name,entry.name,entry.name_bytes+1);
      if (entry.kind==DirectoryKindV2::Directory || entry.kind==DirectoryKindV2::Unknown) {
        frame.cookie=reader.position();
        enter(entry.kind);
      } else {
        canceled=visit(Visit{Event::Entry,w.path,w.path+name,count,frame.handle,0,entry.kind})==Action::Stop;
      }
      continue;
    }
    if (!canceled && !frame.incomplete) {
      rc=current(frame);
      if (rc) { error(rc,w.path,w.path+frame.name); }
    }
    if (canceled || !frame.incomplete) {
      const auto action=visit(Visit{canceled ? Event::Cancel : Event::Leave,w.path,
                                    w.path+frame.name,count-1,frame.handle,0});
      canceled=canceled || action==Action::Stop;
    }
    const int closed=files.close(frame.handle);
    --count;
    if (closed && !canceled) { error(closed,w.path,w.path+frame.name); }
    if (count && !canceled) {
      auto& parent=w.stack[count-1];
      if (frame.incomplete) { parent.incomplete=true; }
      w.path[parent.length]=0;
      rc=current(parent);
      if (rc) { error(rc,w.path,w.path+parent.name); canceled=true; }
      reader.reset(parent.cookie);
    }
  }
  return first ? first : canceled ? S_INTERRUPTED : S_OK;
}
}
