#include "sdk.h"
#include "heap.h"

namespace {

sino::heap::MapResult mapHeapRegion(void*, u32 bytes) {
  const u32 result = AnonMap(bytes);
  const int status = AnonMapStatus(result);
  if (status != S_OK) { return {nullptr, status}; }
  return {(void*)result, S_OK};
}

int unmapHeapRegion(void*, void* base) { return AnonUnmap(base); }

int setHeapRegionPurgeable(void*, void* base, bool enabled) {
  return AnonSetPurgeable(base, enabled);
}

void fatalHeapUnmap(void*, void*, int status) {
  Log("USER HEAP: failed to unmap owned region\n");
  Exit(status);
}

sino::heap::Heap processHeap({nullptr, mapHeapRegion, unmapHeapRegion,
                             setHeapRegionPurgeable, fatalHeapUnmap});

struct HeapLock {
  u32 held = 0;

  void lock() {
    while (__atomic_exchange_n(&held, 1u, __ATOMIC_ACQUIRE)) { Yield(0); }
  }

  void unlock() { __atomic_store_n(&held, 0u, __ATOMIC_RELEASE); }
};

HeapLock heapLock;

} // namespace

/* Provide GCC's MinGW entry hook in the freestanding SNX runtime. */
extern "C" void __main(void) {
}
extern "C" __attribute__((cdecl,noreturn)) void sino_thread_start(int (*entry)(void*), void* argument) {
  sino::thread::exit(entry(argument));
}
void *malloc(u32 bytes) {
  heapLock.lock();
  void* pointer = processHeap.allocate(bytes);
  heapLock.unlock();
  return pointer;
}
void free(void *pointer) {
  if (!pointer) { return; }
  heapLock.lock();
  processHeap.release(pointer);
  heapLock.unlock();
}
void *calloc(u32 count, u32 bytes) {
  if (!bytes || count > (~0u) / bytes) { return nullptr; }
  const u32 total = count * bytes;
  void* pointer = malloc(total);
  if (pointer) { memset(pointer, 0, total); }
  return pointer;
}
void *realloc(void *pointer, u32 bytes) {
  if (!pointer) { return malloc(bytes); }
  if (!bytes) {
    free(pointer);
    return nullptr;
  }

  heapLock.lock();
  const u32 capacity = processHeap.usableSize(pointer);
  void* replacement = nullptr;
  if (capacity) {
    replacement = bytes <= capacity ? pointer : processHeap.allocate(bytes);
  }
  heapLock.unlock();

  // Both allocations stay live while copying. The caller owns the old block.
  if (replacement && replacement != pointer) {
    memcpy(replacement, pointer, capacity);
    free(pointer);
  }
  return replacement;
}
u32 malloc_size(const void *pointer) {
  heapLock.lock();
  const u32 capacity = processHeap.usableSize(pointer);
  heapLock.unlock();
  return capacity;
}
void *memcpy(void *d, const void *s, u32 n) {
  u8 *a = (u8*)d;
  const u8 *b = (const u8*)s;
  while (n--)
    *a++ = *b++;
  return d;
}
void *memset(void *d, int c, u32 n) {
  u8 *a = (u8*)d;
  while (n--)
    *a++ = (u8)c;
  return d;
}
u32 strlen(const char *s) {
  u32 n = 0;
  while (s[n])
    n++;
  return n;
}
int streq(const char *a, const char *b) {
  while (*a && *a == *b) {
    a++;
    b++;
  }
  return *a == *b;
}
void copy(char *a, const char *b) {
  while ((*a++ = *b++)) {
  }
}
void number(u32 v, char *s) {
  char b[12];
  int i = 0;
  do {
    b[i++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (i)
    *s++ = b[--i];
  *s = 0;
}
void Log(const char *s) {
  api(SYS_LOG, (u32)s, 0, strlen(s));
}

namespace {
HeapLock envLock;
char** exported;
struct EnvGuard {
  EnvGuard() { envLock.lock(); }
  ~EnvGuard() { envLock.unlock(); }
};

u32 keyLength(const char* s) {
  u32 i=0;
  while (s[i] && s[i]!='=') ++i;
  return i;
}
bool keyMatches(const char* entry, const char* key, u32 n) {
  for (u32 i=0; i<n; ++i) if (entry[i]!=key[i]) return false;
  return entry[n]=='=';
}

// One allocation owns both the pointer table and its strings. Keep the last
// occurrence of each key, including for raw launches with duplicate entries.
int copyEnv(const char* const* src, char*** result, const char* omit=nullptr,
            const char* add=nullptr) {
  u32 n=0, capacity=1;
  while (src && src[n]) {
    if (++n > STARTUP_MAX/5) return S_LIMIT;
  }
  while (capacity < 2*n) capacity*=2;
  auto** slots=static_cast<const char**>(calloc(capacity,4));
  if (!slots) return S_NOMEM;
  u32 count=add?1:0, bytes=add?strlen(add)+1:0;
  const u32 skip=omit?strlen(omit):0;
  for (u32 i=n;i;) {
    const char* item=src[--i];
    u32 len=keyLength(item);
    if (!len || !item[len]) { free(slots); return S_INVALID; }
    if (omit && keyMatches(item,omit,skip)) continue;
    u32 h=0;
    for (u32 j=0;j<len;++j) h=h*16777619u ^ (u8)item[j];
    h &= capacity-1;
    while (slots[h] && !keyMatches(slots[h],item,len)) h=(h+1)&(capacity-1);
    if (slots[h]) continue;
    slots[h]=item;
    u32 size=strlen(item)+1;
    if (size>STARTUP_MAX-bytes) { free(slots); return S_LIMIT; }
    bytes+=size; ++count;
  }
  if (bytes+4*(count+2)>STARTUP_MAX) { free(slots); return S_LIMIT; }
  auto** out=static_cast<char**>(malloc(4*(count+1)+bytes));
  if (!out) { free(slots); return S_NOMEM; }
  char* pos=(char*)(out+count+1);
  u32 used=0;
  auto append=[&](const char* s) {
    out[used++]=pos;
    do { *pos++=*s; } while (*s++);
  };
  for (u32 i=0;i<capacity;++i) if (slots[i]) append(slots[i]);
  if (add) append(add);
  out[used]=nullptr;
  free(slots);
  *result=out;
  return S_OK;
}
const char* lookup(const char* key,u32 len) {
  for (u32 i=0;exported && exported[i];++i)
    if (keyMatches(exported[i],key,len)) return exported[i]+len+1;
  return nullptr;
}
int changeEnv(const char* name,const char* value,int overwrite) {
  if (!name || !*name || name[keyLength(name)]) return S_INVALID;
  EnvGuard guard;
  u32 len=strlen(name);
  if (lookup(name,len) ? !overwrite : !value) return S_OK;
  char* item=nullptr;
  if (value) {
    u32 size=strlen(value)+1;
    if (u64(len)+1+size>STARTUP_MAX) return S_LIMIT;
    item=(char*)malloc(len+1+size);
    if (!item) return S_NOMEM;
    memcpy(item,name,len); item[len]='='; memcpy(item+len+1,value,size);
  }
  char** next=nullptr;
  int status=copyEnv(exported,&next,name,item);
  free(item);
  if (!status) { free(exported); exported=next; }
  return status;
}
}
extern "C" const StartupInfo* sino_startup() {
  const auto* d=StartupVector();
  if (d && d->envc) {
    int status=copyEnv((char**)d->envp,&exported);
    if (status) Exit(status);
  }
  return d;
}
char* getenv(const char* key) {
  if (!key || !*key || key[keyLength(key)]) return nullptr;
  EnvGuard guard;
  return (char*)lookup(key,strlen(key));
}
int setenv(const char* key,const char* value,int overwrite) {
  return value ? changeEnv(key,value,overwrite) : S_INVALID;
}
int unsetenv(const char* key) { return changeEnv(key,nullptr,1); }
int ExportEnvironment(char*** out) {
  if (!out) return S_INVALID;
  EnvGuard guard;
  return copyEnv(exported,out);
}

int CreateProcessVector(const ProcessCreateSpec* input,u32* pid,u32 argc,
                        const char* const* argv,const char* const* envp) {
  if (!input || input->size!=sizeof(*input) || (argc && !argv)) return S_INVALID;
  SystemInfo sys{};
  int status=QuerySystemInfo(&sys);
  if (status) return status;
  if (!(sys.features & FEATURE_STARTUP_VECTOR) ||
      ((input->startup_flags & INHERIT_FS) && !(sys.features & FEATURE_PROCESS_FS))) return S_NOTSUPPORTED;
  if (argc>STARTUP_MAX/5) return S_LIMIT;
  struct Pack {
    char** env=nullptr;
    u32* offsets=nullptr;
    ~Pack() { free(env); free(offsets); }
  } pack;
  status=envp ? copyEnv(envp,&pack.env) : ExportEnvironment(&pack.env);
  if (status) return status;
  u32 envc=0;
  while (pack.env[envc]) ++envc;
  u32 n=argc+envc, bytes=0;
  if (4*(n+2)>STARTUP_MAX) return S_LIMIT;
  auto item=[&](u32 i) { return i<argc ? argv[i] : pack.env[i-argc]; };
  ProcessCreateSpec s=*input;
  s.startup_flags|=STARTUP_VECTOR;
  s.argc=argc; s.envc=envc; s.argv_bytes=0;
  for (u32 i=0;i<n;++i) {
    if (!item(i)) return S_INVALID;
    u32 size=strlen(item(i))+1;
    if (size>STARTUP_MAX-4*(n+2)-bytes) return S_LIMIT;
    bytes+=size;
    if (i<argc) s.argv_bytes=bytes;
  }
  s.env_bytes=bytes-s.argv_bytes;
  if (n) {
    pack.offsets=(u32*)malloc(n*4+bytes);
    if (!pack.offsets) return S_NOMEM;
  }
  s.offsets=argc?(u32)pack.offsets:0;
  s.env_offsets=envc?(u32)(pack.offsets+argc):0;
  s.argv=n?(u32)(pack.offsets+n):0;
  u32 pos=0;
  for (u32 i=0;i<n;++i) {
    pack.offsets[i]=pos-(i<argc?0:s.argv_bytes);
    const char* source=item(i);
    do {
      if (pos==bytes) return S_INVALID;
      ((char*)s.argv)[pos++]=*source;
    } while (*source++);
  }
  return pos==bytes ? CreateProcess(&s,pid) : S_INVALID;
}
