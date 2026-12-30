#pragma once
#ifdef PAVONIS_SHELL_BRIDGE
// Only the dedicated session fixture probes free slots. Duplicate an existing
// object so that filling the local table cannot exhaust the global object pool.
struct SlotProbe {
  int handles[0xff];
  u32 capacity=0;
  u32 n=0;
  void fill() {
    SystemInfo info{};
    if (QuerySystemInfo(&info) != S_OK || !info.max_handles || info.max_handles > 0xff) { Exit(1); }
    capacity = info.max_handles;
    for (;;) {
      int h=api(SYS_DUP,homeDirectory,FS_LOOKUP,0);
      if (h==S_LIMIT) return;
      if (h<0 || n==capacity) Exit(1);
      handles[n++]=h;
    }
  }
  void release(u32 count) { while (count-- && n) Close(handles[--n]); }
  ~SlotProbe() { release(n); }
};
static u32 peakHandles, probeCapacity, probeIssues;
static void sampleSlots() {
  if (!streq(shellMode,"shell-chain-test") || !getenv("MEASURE_SLOTS")) return;
  SlotProbe probe;
  probe.fill();
  probeCapacity = probe.capacity;
  probeIssues += probe.n;
  if (probe.capacity-probe.n>peakHandles) { peakHandles=probe.capacity-probe.n; }
}
#else
static inline void sampleSlots() {}
#endif

// Borrow the original CLI handles. A derived stream belongs to the set of
// roles still referring to it, including snapshots made by 2>&1.
struct ShellBindings {
  u32 in=cli.in,out=cli.out,err=cli.err;
  void bind(u32& role,u32 next) {
    u32 old=role;
    role=next;
    if (old!=cli.in && old!=cli.out && old!=cli.err &&
        old!=in && old!=out && old!=err) Close(old);
  }
  ~ShellBindings() {
    bind(in,cli.in); bind(out,cli.out); bind(err,cli.err);
  }
  bool fail(const char* name,int rc) {
    char n[12]; number(0u-(u32)rc,n);
    const char* parts[]={"redirect: ",name,": error -",n," (",StatusText(rc),")\n"};
    for (const char* part:parts)
      if (paint(cli.err,part,strlen(part),palette.index[shade::Error])<0) break;
    status(1,PROCESS_EXITED,0);
    return false;
  }
  bool validate() {
    static char path[SHELL_PATH_BYTES];
    // Check all expanded spellings before the first destructive open.
    for (u32 i=0;i<targets.argc;++i) {
      const char* name=targets.bytes+targets.offsets[i];
      int rc=shell_path(name,path);
      if (rc<0) return fail(name,rc);
    }
    return true;
  }
  bool apply(const ShellStage& cmd,bool& dirty) {
    using Op=ShellOp;
    static char path[SHELL_PATH_BYTES];
    u32 target=0;
    for (u32 i=cmd.first;i<cmd.end;++i) {
      Op op=parsed.tokens[i].op;
      if (op==Op::Word) continue;
      if (op==Op::Merge) { bind(err,out); continue; }
      const char* name=targets.bytes+targets.offsets[target++];
      int rc=shell_path(name,path);
      if (rc<0) return fail(name,rc);
      bool input=op==Op::Input;
      bool append=op==Op::Append || op==Op::ErrorAppend;
      if (!input && !writable) return fail(name,S_READONLY);
      u32 flags=input ? 0 : OPEN_CREATE | (append ? 0 : OPEN_TRUNCATE);
      int file=OpenAtV2(root,path,input?FS_READ:FS_WRITE,flags);
      if (file<0) return fail(name,file);
      dirty |= !input;
      int stream=FileStream(file,input?STREAM_MODE_READ:append?STREAM_MODE_APPEND:STREAM_MODE_WRITE);
      sampleSlots();
      Close(file);
      if (stream<0) return fail(name,stream);
      bind(input?in:(op==Op::Error || op==Op::ErrorAppend)?err:out,stream);
    }
    return true;
  }
  void launchError(int rc,const char* missing) {
    char n[12]; number(0u-(u32)rc,n);
    const char* prefix=missing?"unknown command: ":rc==S_NOTFOUND?"not found -":
                       rc==S_DENIED?"execution denied -":"start failed -";
    const char* detail=missing?missing:n;
    const char* parts[]={prefix,detail,"\n"};
    for (const char* part:parts) {
      if (paint(err,part,strlen(part),palette.index[shade::Error])<0) {
        put("cannot write launch diagnostic\n");
        break;
      }
    }
    status(rc==S_NOTFOUND?127:126,0,rc);
  }
};

// Match the startup vector's string and pointer budget before opening files.
static bool fitsStartup() {
  char** env=nullptr;
  if (ExportEnvironment(&env)<0) return false;
  u64 bytes=8;
  for (u32 i=0;i<words.argc;++i) bytes+=5+strlen(args[i]);
  for (u32 i=0;env[i];++i) bytes+=5+strlen(env[i]);
  free(env);
  return bytes<=STARTUP_MAX;
}
