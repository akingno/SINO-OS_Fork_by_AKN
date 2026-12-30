#pragma once
#include "../platform/include/name_match.h"

namespace globbing {
struct Frame {
  int dir;
  u32 prefix,begin,end;
  u64 cookie;
};
struct Scratch {
  Frame frames[FILE_V2_PATH_BYTES/2+1];
  u8 page[4096];
  char path[FILE_V2_PATH_BYTES], lookup[FILE_V2_PATH_BYTES];
};
inline bool active(const char* word,const u8* mask) {
  for (u32 i=0;word[i];++i) { if (mask[i]) { return true; } }
  return false;
}
// Only active components require enumeration. Resolve literal prefixes and
// suffixes through VFS so that .., mount points and trailing slashes work.
template<class Emit>
int enumerate(const char* word,const u8* mask,Emit emit) {
  static Scratch w;
  u32 depth=0, used=0, at=0;
  pavonis::directory_v2::Reader reader;
  const bool home=path_prefix(word,"~");
  auto resolve=[&]() {
    const char* path=used?w.path:".";
    return home ? shell_path(path,w.lookup) : raw_path(cwd,path,w.lookup);
  };
  auto descend=[&]() -> int {
    for (;;) {
      const u32 start=at;
      bool pattern=false;
      while (word[at] && word[at]!='/') { pattern|=mask[at++]!=0; }
      if (pattern) {
        int rc=resolve();
        if (rc) { return rc; }
        const int dir=files.open(root,w.lookup,FS_ENUM,OPEN_DIRECTORY);
        if (dir<0) {
          if (depth && (dir==S_NOTFOUND || dir==S_NOTDIR)) { return S_OK; }
          return dir;
        }
        w.frames[depth++]={dir,used,start,at,0};
        reader.reset();
        return S_OK;
      }
      if (word[at]) { ++at; }
      if (at-start>=sizeof(w.path)-used) { return S_NAMETOOLONG; }
      memcpy(w.path+used,word+start,at-start);
      used+=at-start;
      w.path[used]=0;
      if (word[at]) { continue; }
      int rc=resolve();
      if (rc) { return rc; }
      int h=files.open(root,w.lookup,FS_READ,0);
      if (h==S_ISDIR) { h=files.open(root,w.lookup,FS_ENUM,OPEN_DIRECTORY); }
      if (h==S_NOTFOUND || h==S_NOTDIR) { return S_OK; }
      if (h<0) { return h; }
      rc=files.close(h);
      return rc ? rc : emit(w.path);
    }
  };
  u32 scanned=0;
  int status=descend();
  while (depth && !status) {
    if (!(++scanned%128) && interrupted()) { status=S_INTERRUPTED; break; }
    Frame& frame=w.frames[depth-1];
    pavonis::directory_v2::EntryView entry{};
    bool present;
    status=reader.next(files,frame.dir,w.page,sizeof(w.page),entry,present);
    if (status) { break; }
    if (!present) {
      status=files.close(frame.dir);
      if (--depth) { reader.reset(w.frames[depth-1].cookie); }
      continue;
    }
    if (pavonis::directory_v2::special(entry.name) ||
        (entry.name[0]=='.' && word[frame.begin]!='.') ||
        !pavonis::names::match(word+frame.begin,frame.end-frame.begin,entry.name,mask+frame.begin)) {
      continue;
    }
    if (word[frame.end] && entry.kind==DirectoryKindV2::Regular) { continue; }
    used=frame.prefix+entry.name_bytes;
    if (used>=sizeof(w.path)) { status=S_NAMETOOLONG; break; }
    memcpy(w.path+frame.prefix,entry.name,entry.name_bytes+1);
    if (!word[frame.end]) { status=emit(w.path); continue; }
    frame.cookie=reader.position();
    at=frame.end;
    status=descend();
  }
  while (depth) { files.close(w.frames[--depth].dir); }
  return status;
}

inline void sort(const char** items,u32 n) {
  auto swap=[&](u32 i,u32 j) { auto* p=items[i]; items[i]=items[j]; items[j]=p; };
  auto sift=[&](u32 i,u32 end) {
    while (2*i+1<end) {
      u32 child=2*i+1;
      if (child+1<end && pavonis::names::compare(items[child],items[child+1])<0) { ++child; }
      if (pavonis::names::compare(items[i],items[child])>=0) { break; }
      swap(i,child);
      i=child;
    }
  };
  for (u32 i=n/2;i;--i) { sift(i-1,n); }
  for (u32 i=n;i>1;--i) { swap(0,i-1); sift(0,i-1); }
}

// Freeze argv and redirect spellings before opening any pipeline endpoint.
// The launch pass may rewrite args but may not enumerate the directory again.
struct Snapshot {
  char* data;
  u32 argc,bytes,redirects;
  void select() const {
    words.bytes=data;
    words.argc=argc;
    u32 pos=0;
    for (u32 i=0;i<argc;++i) {
      args[i]=data+pos;
      pos+=strlen(args[i])+1;
    }
    targets.bytes=data+bytes;
    targets.argc=redirects;
    pos=0;
    for (u32 i=0;i<redirects;++i) {
      targets.offsets[i]=pos;
      pos+=strlen(targets.bytes+pos)+1;
    }
  }
  bool fail(const char* what,const char* word=nullptr,int rc=0) {
    put(what);
    if (word) { put(": "); put(word); }
    if (rc) { put(" ("); put(StatusText(rc)); put(")"); }
    put("\n");
    status(2,PROCESS_EXITED,rc);
    return false;
  }
  bool capture(const ShellStage& cmd,i32 previous) {
    auto* mask=(u8*)expanded+2*STARTUP_MAX;
    int rc=shell_expand(line,parsed,cmd,words,targets,expanded,expanded+STARTUP_MAX,
                        STARTUP_MAX,getenv,previous,mask);
    if (!rc) { rc=nick::active.expand(line,parsed,cmd,words,STARTUP_MAX,mask); }
    if (rc) { return fail(rc==-2?"argument limit":"syntax error"); }
    const auto* entry=words.argc?shell_command(words.bytes):nullptr;
    const bool paths=entry && (entry->kind==2 || entry->kind==5 || streq(entry->name,"cd"));
    char* pool=expanded+4*STARTUP_MAX;
    char* names=pool+STARTUP_MAX;
    u32 targetBytes=0;
    for (u32 pass=0;pass<2;++pass) {
      const auto& src=pass?targets:words;
      for (u32 i=0;i<src.argc;++i) {
        const char* word=src.bytes+src.offsets[i];
        const u8* bits=mask+pass*STARTUP_MAX+src.offsets[i];
        const bool pattern=(i || pass) && active(word,bits);
        const u32 before=argc;
        u32 matches=0;
        auto encode=[&](const char* text) {
          return (paths && *text=='-') ||
              ((paths || pass) && path_prefix(text,"~") && !path_prefix(word,"~"));
        };
        auto add=[&](const char* text) -> int {
          if (pass && matches) { ++matches; return S_LIMIT; }
          ++matches;
          // Encode operand provenance for path-aware workers only. In
          // particular a generated -- must never consume the next word.
          const bool literal=text!=word && encode(text);
          u32& used=pass?targetBytes:bytes;
          const u32 n=strlen(text)+1, prefix=literal?2u:0u;
          if (prefix+n>STARTUP_MAX-used || (!pass && used+n+prefix+4*(argc+3)>STARTUP_MAX)) {
            return S_LIMIT;
          }
          char* dst=(pass?names:pool)+used;
          if (!pass) { args[argc++]=dst+prefix; }
          if (literal) { dst[0]='.'; dst[1]='/'; }
          memcpy(dst+prefix,text,n);
          used+=n+prefix;
          return S_OK;
        };
        if (pattern) {
          rc=enumerate(word,bits,add);
          if (rc==S_INTERRUPTED && execution.stop) { return false; }
          if (pass && (matches>1 || (!rc && !matches))) { return fail("ambiguous redirect",word); }
          if (rc) { return fail(rc==S_LIMIT?"argument limit":"glob",word,rc); }
          if (!pass && matches>1) { sort(args+before,matches); }
          if (!pass && paths) {
            // Sort raw bytes before exposing the encoded operand to the worker.
            for (u32 j=before;j<argc;++j) {
              if (encode(args[j])) { args[j]-=2; }
            }
          }
        }
        if (!matches && add(word)) { return fail("argument limit"); }
      }
    }
    data=static_cast<char*>(malloc(bytes+targetBytes+1));
    if (!data) { return fail("not enough memory"); }
    u32 pos=0;
    for (u32 i=0;i<argc;++i) {
      const u32 n=strlen(args[i])+1;
      memcpy(data+pos,args[i],n);
      pos+=n;
    }
    redirects=targets.argc;
    memcpy(data+bytes,names,targetBytes);
    return true;
  }
};
}
