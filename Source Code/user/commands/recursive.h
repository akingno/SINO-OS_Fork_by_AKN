#pragma once
namespace file_commands::recursive {
using namespace pavonis::walk;
static char source[FILE_V2_PATH_BYTES],dest[FILE_V2_PATH_BYTES],prefix[FILE_V2_PATH_BYTES];
inline bool same(const FileStatV2& a,const FileStatV2& b) {
  return a.mount_id==b.mount_id && a.object_key==b.object_key;
}
inline bool trim(char* path) {
  u32 n=strlen(path);
  while (n && path[n-1]=='/') { path[--n]=0; }
  while (n && path[n-1]!='/') { --n; }
  return path[n] && !streq(path+n,".") && !streq(path+n,"..");
}
// Resolve each actual prefix, including "." and "..". Every observation
// precedes a conditional mutation. No lexical normalization grants access.
inline int exclude(int root,const char* path,const FileStatV2& forbidden,bool missing) {
  copy(prefix,path);
  for (u32 i=0;prefix[i];) {
    while (prefix[i]=='/') { ++i; }
    if (!prefix[i]) { break; }
    while (prefix[i] && prefix[i]!='/') { ++i; }
    const char saved=prefix[i];
    prefix[i]=0;
    Handle dir(OpenAtV2(root,prefix,FS_LOOKUP,OPEN_DIRECTORY));
    prefix[i]=saved;
    if (missing && !saved && dir.value==S_NOTFOUND) { return S_OK; }
    FileStatV2 stat{};
    int rc=dir.value<0 ? dir.value : FileGetStatV2(dir.value,&stat);
    if (rc) { return rc; }
    if (same(stat,forbidden)) { return S_INVALID; }
  }
  return S_OK;
}
inline int ensure(int root,const char* path,Guard& guard) {
  Handle dir(OpenAtV2(root,path,FS_LOOKUP,OPEN_DIRECTORY));
  if (dir.value==S_NOTFOUND) {
    dir.value=pavonis::file_v2::Client(guard).open(root,path,FS_LOOKUP,OPEN_DIRECTORY|OPEN_CREATE|OPEN_EXCLUSIVE);
  }
  FileStatV2 stat{};
  int rc=dir.value<0 ? dir.value : FileGetStatV2(dir.value,&stat);
  return rc ? rc : stat.mount_id==guard.mount() ? S_OK : S_CROSSDEV;
}
inline int treeOperation(int root,const char* cwd,Guard& guard,bool copying,Report report) {
  Handle start(OpenAtV2(root,source,FS_LOOKUP,OPEN_DIRECTORY));
  const bool directory=start.value!=S_NOTDIR;
  if (!directory) { start.value=OpenAtV2(root,source,FS_READ); }
  FileStatV2 initial{};
  int rc=start.value<0 ? start.value : FileGetStatV2(start.value,&initial);
  if (rc) { return rc; }
  if (initial.mount_id!=guard.mount()) { return S_CROSSDEV; }
  if (directory) {
    if (copying) {
      rc=exclude(root,target,initial,true);
      if (!rc) {
        Handle existing(OpenAtV2(root,target,FS_LOOKUP,OPEN_DIRECTORY));
        if (existing.value>0) {
          FileStatV2 other{};
          rc=FileGetStatV2(existing.value,&other);
          if (!rc) { rc=exclude(root,source,other,false); }
        } else if (existing.value!=S_NOTFOUND) { rc=existing.value; }
      }
    } else {
      rc=exclude(root,"home/user",initial,false);
      if (!rc) { rc=exclude(root,cwd,initial,false); }
    }
    if (rc) { return rc; }
  }
  const u32 skip=strlen(source),base=copying?strlen(target):0;
  int failure=S_OK;
  auto visit=[&](const Visit& item) {
    if (item.event==Event::Cancel) { return Action::Continue; }
    int error=item.error;
    const bool file=item.event==Event::Entry;
    if (!error && item.event==Event::Enter) {
      FileStatV2 st{};
      error=FileGetStatV2(item.directory,&st);
      if (!error && st.mount_id!=guard.mount()) { error=S_CROSSDEV; }
    }
    if (!error && copying && item.event!=Event::Leave) {
      const char* suffix=item.path+skip;
      if (base+strlen(suffix)>=sizeof(dest)) { error=S_NAMETOOLONG; }
      else {
        memcpy(dest,target,base);
        copy(dest+base,suffix);
        if (file) {
          Handle input(OpenAtV2(root,item.path,FS_READ));
          error=input.value<0 ? input.value : replace(root,dest,input.value,&guard);
        } else { error=ensure(root,dest,guard); }
      }
    }
    if (!error && !copying && (file || item.event==Event::Leave)) {
      error=pavonis::file_v2::Client(guard).remove(root,item.path,!file);
      if (!error) { return Action::Rescan; }
    }
    if (error) {
      if (report) { report(item.path,error); }
      failure=error;
      return Action::Stop;
    }
    return Action::Continue;
  };
  rc=walkTree(root,"",source,visit);
  return failure ? failure : rc;
}
inline int execute(const CommandView& cli,int root,const char* cwd,const path_args::Options& opts,
                   bool copying,Report report) {
  Guard guard;
  if (opts.recursive) {
    Handle home(OpenAtV2(root,"home",FS_LOOKUP,OPEN_DIRECTORY));
    int rc=home.value<0 ? home.value : guard.begin(home.value);
    if (rc) { return rc; }
  }
  for (u32 i=opts.first;i<cli.argc;++i) {
    int rc=resolve(cwd,arg(cli,i),source);
    if (!rc && opts.recursive) {
      const u32 length=strlen(source);
      if (!trim(source)) { rc=S_INVALID; }
      else if (length!=strlen(source)) {
        Handle checked(OpenAtV2(root,source,FS_LOOKUP,OPEN_DIRECTORY));
        if (checked.value<0) { rc=checked.value; }
      }
    }
    if (!rc && copying) {
      rc=resolve(cwd,arg(cli,i+1),dest);
      if (!rc) { rc=destination(root,source,dest); }
      if (!rc && opts.recursive && !trim(target)) { rc=S_INVALID; }
    }
    if (!rc && !opts.recursive) {
      Handle input(OpenAtV2(root,source,FS_READ));
      return input.value<0 ? input.value : replace(root,target,input.value);
    }
    if (!rc) { rc=treeOperation(root,cwd,guard,copying,report); }
    if (rc) {
      if (report) { report(arg(cli,i),rc); return Partial; }
      return rc;
    }
    if (copying) { break; }
  }
  return S_OK;
}
}
