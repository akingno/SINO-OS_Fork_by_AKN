// Only included by the remote console host. The worker owns transport and
// stage handles. The display thread alone reads physical PS/2 decisions.
namespace deployment {
constexpr u32 protocol=2, machine=3, abi=1, chunk=1016;
constexpr u32 features=15; // streams, files-v2, terminal, threads
struct Info {
  u64 boot;
  u32 maximum, block, supported, version, arch, note;
};
using Manifest=InstallManifest;
static_assert(sizeof(Manifest)==180 && sizeof(Info)==32);
enum class Phase : u32 { Unknown, Receiving, Pending, Active, Rejected, Unconfirmed, Committed, Removed };
struct Receipt {
  Manifest manifest;
  Receipt* next;
  int status;
  Phase phase;
  u32 received, selected;
};
static Receipt* history;
static u32 retained, receiptBudget;
// Records are never reused during this boot. A late answer can only refer
// to the expired request, even if a new transfer uses the same display.
static Receipt* pending;
static Receipt* accepted;
static Receipt* rejected;
static Receipt* current() { return __atomic_load_n(&pending,__ATOMIC_ACQUIRE); }
static bool equal(const void* a,const void* b,u32 n) {
  for (u32 i=0;i<n;++i) {
    if (((const u8*)a)[i]!=((const u8*)b)[i]) { return false; }
  }
  return true;
}
static void hex(const u8* bytes,u32 n,char* out) {
  constexpr char alphabet[]="0123456789abcdef";
  for (u32 i=0;i<n;++i) {
    out[i*2]=alphabet[bytes[i]>>4];
    out[i*2+1]=alphabet[bytes[i]&15];
  }
  out[n*2]=0;
}
enum class Review : u8 { Inactive, Dismissed, Interrupt };
static Review review() {
  Receipt* r=current();
  if (!r) { return Review::Inactive; }
  char digest[65];
  hex(r->manifest.digest,32,digest);
  digest[32]=0;
  char tail[33];
  hex(r->manifest.digest+16,16,tail);
  const auto& m=r->manifest;
  char generation[12],target[12],selected[12];
  number(m.expected,generation);
  number(m.target?m.target:m.expected+1,target);
  number(r->selected,selected);
  const char* action=m.action==InstallAction::Activate?"Install and select":
                     m.action==InstallAction::Candidate?"Store candidate only":
                     m.action==InstallAction::Select?"Select stored version":"Uninstall ALL versions";
  const char* lines[]={"PAVONIS   LOCAL INSTALL", "Source: direct serial cable",action,
    m.name,"Expected generation",generation,"Current version (0 = none)",selected,
    "Requested version",m.action==InstallAction::Uninstall?"none":target,
    "SHA-256",digest,tail,"Ctrl+Y approve   Esc reject   Ctrl+C job"};
  const u32 cols=viewport.columns, rows=viewport.rows;
  bool ok=cols>=40 && rows>=14 && cols<=ConsoleCellBudget;
  for (u32 y=0;ok && y<rows;++y) {
    const char* text=y<sizeof(lines)/sizeof(*lines)?lines[y]:"";
    for (u32 x=0;x<cols;++x) {
      stripe[x]={*text?(u32)*text++:32u,15,1,0};
    }
    ConsoleRegion region{sizeof(region),ConsoleVersion,viewport.control,viewport.binding,viewport.layout,
      0,y,cols,1,cols,(u32)stripe,cols*sizeof(TerminalCell),y+1==rows,ConsoleHidden};
    ok=ConsoleSubmit(region)==S_OK;
  }
  // Never approve from typeahead. A foreground interrupt is not a vote.
  while (ok && current()==r) {
    int k=ConsoleReadKey();
    if (k==3) { return Review::Interrupt; }
    if (k<=0) { ok=k==0; break; }
  }
  while (ok && current()==r) {
    int key=ConsoleReadKey();
    if (!key) { Yield(1); continue; }
    if (key==3) { return Review::Interrupt; }
    if (key<0) { ok=false; break; }
    if (key==25 || key==27) {
      __atomic_store_n(key==25 ? &accepted : &rejected,r,__ATOMIC_RELEASE);
      return Review::Dismissed;
    }
    // Ignore auto-repeat of Ctrl+G and unrelated keys on this trusted page.
  }
  if (!ok) { Log("CONSOLE install review unavailable\n"); }
  return Review::Dismissed;
}
static Info capabilities() {
  InstallCapacity cap{};
  SystemInfo sys{};
  SystemSnapshot mem{};
  if (api(SYS_CONSOLE,(u32)ConsoleOp::InstallCapacity,(u32)&cap,sizeof(cap)) ||
      QuerySystemInfo(&sys) || QuerySystemSnapshot(&mem)) { return {}; }
  // Bound admission by the image window, current RAM headroom and P2.
  // No reservation is implied. Stage writes and the loader recheck resources.
  u64 memory=(u64)(mem.low_free+mem.high_free)*mem.page_bytes/2;
  // Reserve at most 1/1024 of initial free RAM for non-evictable replay
  // receipts. Refuse new transactions before losing a previous result.
  if (!receiptBudget) { receiptBudget=(u32)(memory/512); }
  u64 limit=memory<cap.available?memory:cap.available;
  return {cap.boot,limit<sys.image_bytes?(u32)limit:sys.image_bytes,chunk,features,protocol,machine,abi};
}
static int readRecord(InstallRecord& row) {
  return api(SYS_CONSOLE,(u32)ConsoleOp::InstallRecord,(u32)&row,sizeof(row));
}
static bool uploading(const Manifest& m) {
  return m.action==InstallAction::Activate || m.action==InstallAction::Candidate;
}
static Phase completed(const Manifest& m) {
  if (m.action==InstallAction::Candidate) { return Phase::Committed; }
  if (m.action==InstallAction::Uninstall) { return Phase::Removed; }
  return Phase::Active;
}
static int preflight(const Manifest& m,u32 generation) {
  Info c=capabilities();
  if (!c.boot || c.boot!=m.boot || m.expected!=generation || m.expected==~0u) { return S_CHANGED; }
  if (m.arch!=machine || m.note!=abi || m.version!=protocol || (m.required&~features)) { return S_NOTSUPPORTED; }
  if (uploading(m) && (!m.bytes || m.bytes>c.maximum)) { return S_NOSPC; }
  u8 zeros[32]{};
  if (equal(m.operation,zeros,16) || !m.name[0] || m.name[26] || m.name[27]) { return S_INVALID; }
  if (m.action!=InstallAction::Uninstall && (equal(m.digest,zeros,32) ||
      equal(m.build,zeros,32) || equal(m.sdk,zeros,32))) { return S_INVALID; }
  if (!uploading(m) && m.action!=InstallAction::Select && m.action!=InstallAction::Uninstall) { return S_INVALID; }
  u32 n=strlen(m.name);
  for (u32 i=0;i<n;++i) {
    char ch=m.name[i];
    if (!(ch>='a' && ch<='z') && !(i && ((ch>='0' && ch<='9') || ch=='-' || ch=='_'))) { return S_INVALID; }
  }
  if (!equal(m.name+n,zeros,sizeof(m.name)-n)) { return S_INVALID; }
  return S_OK;
}
static void result(const Receipt* r,int error=0) {
  u32 state[]={(u32)(error?error:r->status),(u32)(error?Phase::Unknown:r->phase),
               error?0:r->received,!error && !r->status?r->manifest.expected+1:0u};
  memcpy(reply.body,state,sizeof(state));
  if (!error) { memcpy(reply.body+sizeof(state),&r->manifest,sizeof(Manifest)); }
  send(InstallState,0,reply.body,sizeof(state)+(error?0:sizeof(Manifest)));
}
static int decision(Receipt& r) {
  r.phase=Phase::Pending;
  __atomic_store_n(&pending,&r,__ATOMIC_RELEASE);
  int rc=S_TIMEOUT;
  if (send(LocalDecision,0,r.manifest.operation,16)) {
    u32 begin=StreamTicks();
    while (!elapsed(begin,12000)) {
      if (next()) {
        if (interrupted()) { rc=S_INTERRUPTED; break; }
        continue;
      }
      if (__atomic_load_n(&rejected,__ATOMIC_ACQUIRE)==&r) { rc=S_DENIED; break; }
      if (__atomic_load_n(&accepted,__ATOMIC_ACQUIRE)==&r) { rc=S_OK; break; }
      Yield(1);
    }
  } else { rc=S_IO; }
  __atomic_store_n(&pending,(Receipt*)nullptr,__ATOMIC_RELEASE);
  return rc;
}
static int receive(Receipt& r) {
  Transfer t;
  int rc=S_OK;
  if (uploading(r.manifest)) {
    t.installing=true;
    t.total=r.manifest.bytes;
    t.dir.h=OpenAtV2(directory,"home",FS_LOOKUP|FS_READ|FS_WRITE|FS_CREATE|FS_REMOVE|FS_COMMIT,OPEN_DIRECTORY);
    if (t.dir.h<0) { return t.dir.h; }
    char name[48]=".pavonis-";
    hex(r.manifest.operation,16,name+9);
    t.stage.h=pavonis::replacement::stage(t.dir.h,name,0,{});
    if (t.stage.h<0) { return t.stage.h; }
    rc=t.upload();
    r.received=(u32)t.offset;
    if (rc) { return rc; }
  }
  rc=decision(r);
  if (rc) { return rc; }
  InstallChange a{(u32)t.stage.h,r.manifest};
  rc=api(SYS_CONSOLE,(u32)ConsoleOp::InstallChange,(u32)&a,sizeof(a));
  if (rc==S_IO || rc==S_CHANGED) { r.phase=Phase::Unconfirmed; }
  return rc;
}
static bool dispatch() {
  if (in.flags) { return false; }
  if (in.type==DeployInfo && !in.length) {
    Info c=capabilities();
    send(DeployInfo,0,&c,sizeof(c));
    return true;
  }
  if ((in.type==Catalog || in.type==Instance) && in.length==4) {
    InstallRecord row{};
    InstallInstance instance{};
    bool records=in.type==Catalog;
    void* dst=records?(void*)&row:(void*)&instance;
    u32 n=records?sizeof(row):sizeof(instance);
    memcpy(dst,in.body,4);
    int rc=api(SYS_CONSOLE,(u32)(records?ConsoleOp::InstallRecord:ConsoleOp::InstallInstance),(u32)dst,n);
    if (rc && rc!=S_NOTFOUND) { result(nullptr,rc); }
    else { send(in.type,0,dst,rc?0:n); }
    return true;
  }
  if (in.type!=Install && in.type!=Inspect) { return false; }
  bool query=in.type==Inspect;
  if (in.length!=(query?16:sizeof(Manifest))) { result(nullptr,S_INVALID); return true; }
  for (Receipt* r=history;r;r=r->next) {
    if (!equal(r->manifest.operation,in.body+(query?0:8),16)) { continue; }
    result(r,query || equal(&r->manifest,in.body,sizeof(Manifest))?0:S_CHANGED);
    return true;
  }
  Manifest m{};
  if (!query) { memcpy(&m,in.body,sizeof(m)); }
  u32 generation=0,selected=0;
  bool target=false;
  for (u32 i=1;i;++i) {
    InstallRecord row{};
    row.index=i;
    int status=readRecord(row);
    if (status==S_NOTFOUND) { break; }
    if (status) { result(nullptr,status); return true; }
    const Manifest& stored=row.manifest;
    if (equal(stored.operation,in.body+(query?0:8),16)) {
      Receipt saved{stored,nullptr,0,completed(stored),uploading(stored)?stored.bytes:0,0};
      result(&saved,query || equal(&stored,&m,sizeof(m))?0:S_CHANGED);
      return true;
    }
    if (query || !equal(stored.name,m.name,sizeof(m.name))) { continue; }
    generation=stored.expected+1;
    if (row.active) { selected=generation; }
    if (generation==m.target && uploading(stored) && !row.removed &&
        equal(stored.digest,m.digest,32) && equal(stored.build,m.build,32)) { target=true; }
  }
  if (query) { result(nullptr,S_NOTFOUND); return true; }
  if (m.action==InstallAction::Select && !target) { result(nullptr,S_NOTFOUND); return true; }
  int rc=preflight(m,generation);
  if (rc) { result(nullptr,rc); return true; }
  if (receiptBudget-retained<sizeof(Receipt)) { result(nullptr,S_LIMIT); return true; }
  auto* r=(Receipt*)calloc(1,sizeof(Receipt));
  if (!r) { result(nullptr,S_NOMEM); return true; }
  r->manifest=m;
  r->selected=selected;
  r->next=history;
  history=r;
  retained+=sizeof(Receipt);
  r->phase=Phase::Receiving;
  r->status=receive(*r);
  if (!r->status) { r->phase=completed(m); }
  else if (r->phase!=Phase::Unconfirmed) { r->phase=Phase::Rejected; }
  result(r);
  return true;
}
}
