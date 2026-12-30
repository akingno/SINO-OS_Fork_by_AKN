> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# OS interface

The user ABI provides discovery, strict process policy, completion records and
thread-level blocking waits. See the contracts for [streaming host CLI](bounded-cli.md),
[file objects](file-objects.md), [pipe streams](stream-pipes.md) and
[text sessions](terminal-sessions.md). The Ring 3 [Shell](user-shell.md)
uses text sessions through the [console frontend](text-console.md).
The ELF32 loader requires Pavonis ABI 1. The policy test pins the ABI 1 syscall
numbers in `0x100..0x12e` independently of the executable format. Negative
errors and the whole-file Write success value of zero follow the syscall ABI.

Retired numbers return `S_INVALID` under both compatibility and strict policy.
The range `0x117..0x122` formerly used for loopback sockets stays reserved.
Dispatch rejects it before checking capabilities or touching user buffers.
Capability mask `0x02` and object kind 3 remain unassigned. The following
`SYS_MOVE` slot stays at `0x123` and is itself retired.
The old thread calls `0x111` and `0x112`, `SYS_LEASE`, and the GUI window, scene,
event, clipboard, open-path and drop-zone calls all remain reserved. Live calls
still require their normal policy and rights checks.

Ring 3 uses x87 for float and double. The scheduler requires CPUID FPU and TSC.
A first #NM enables the clean state for that thread. Subsequent dispatches
restore its 108-byte state and save and scrub it on return. The initial control
word is 0x027f (53-bit precision, nearest-even, all exceptions masked).
Unmasked #MF terminates the faulting process with vector 16. SSE register
instructions remain disabled (#UD, vector 6). The SDK emits no MMX. On CPUs
with MMX its registers alias the saved x87 stack. Kernel code stays soft-float.
See [floating-point SDK](floating-point.md).

进程创建、管理、ProcessInfoV2 状态和CPU记账见[进程契约](process-management.md)。旧创建/取消/枚举及有限运行编号全部退役。

## 定向文件流与流信息

SYS_STREAM_READ / WRITE 的单次请求上限为 65536 字节。终端客户端按最多 4096 字节的前缀访问用户缓冲区，原生 SYS_TERMINAL 读写仍拒绝超出 4096 字节的请求。正数短传输只确认已传输的字节。宿主 Run 的输入预装上限仍为 4096 字节。

两个调用均允许严格进程使用。句柄只在调用进程内有效。

| 调用 | EBX | ECX | EDX | 返回 |
| --- | --- | --- | --- | --- |
| SYS_FILE_STREAM (0x164) | 普通文件句柄 | STREAM_MODE_READ=1、WRITE=2、APPEND=4 三选一 | 0 | 新流句柄或负状态 |
| SYS_STREAM_INFO (0x165) | 流句柄 | 可写 StreamInfo 地址 | 40 | 0 或负状态 |

`FileStream` 要求源句柄持有 FS_READ 或对应的 FS_WRITE。未知模式、组合模式和非零保留参数返回 S_INVALID。目录、Stage、错误方向和无效句柄返回 S_BADHANDLE。派生不创建或截断文件。复制流时读流用 FS_READ，写和追加流用 FS_WRITE。

`QueryStreamInfo` 输出 v1 的四个 u32（size、version、type、mode）和三个 u64（mount_id、object_key、length）。类型 STREAM_FILE=1、STREAM_PIPE=2、STREAM_TERMINAL=3。终端主客户端可同时具有读写模式。非文件的三个 u64 为零。只写流也可查询自身身份和当前长度。与 FileStatV2 比较时同时检查卷和对象身份，并保持两端打开。长度只是查询时的值。详见[文件流](file-objects.md#sequential-streams)。

## Crash diagnostics

SYS_KLOG_READ (0x163) takes a writable EBX destination, ECX capacity
(1–16384 bytes) and zero EDX. Both policies may read the newest bytes in
chronological order without consuming them. Returns a byte count or a negative
error, with no trailing NUL. See [crash reports](crash-reports.md).

## Versioned read-only queries

`QuerySystemInfo(SystemInfo*)` calls SYS_SYSTEM_INFO (0x12f).
`QueryStartInfo(StartInfo*)` calls SYS_START_INFO (0x130).
Registers: EBX = output address, ECX = capacity in bytes, EDX = 0 (reserved).
Both return 0 on success, S_INVALID on insufficient capacity, invalid/wrong-rights
output or nonzero reserved flags. Failure leaves output unchanged. On success,
only the defined structure is written; any capacity beyond it remains untouched.
Older kernels return S_INVALID for these unknown calls. Both policies may query.
The zero-flags v1 calls retain these fixed sizes; a future larger version needs
an explicit selector or new call, not a larger minimum for existing callers.

SystemInfo and StartInfo fields are little-endian u32, in listed order, aligned to four bytes.
`size` is the bytes returned, `version` is 1, and reserved output fields are zero.

SystemInfo (48 bytes): size, version, features, ticks_hz, max_processes,
max_threads, max_handles, max_objects, max_file, image_bytes, stack_bytes, reserved.
Current values after the first three fields: 100, 64, 64, 255, 1024, 0, 1073741824,
1048576, 0. stack_bytes describes the main stack reservation. Limits describe current hard maxima, not available capacity or a promise
that allocation will succeed. ticks_hz is the current PIT frequency.

The kernel counts delivered IRQ0 interrupts from the start of PIT service.
The nominal frequency is 100 Hz. `SYS_TICKS` still returns the low 32 bits,
and relative waits retain their existing wraparound arithmetic. The kernel
increments a high word on low-word rollover before processing the scheduler
tick. `kernel_ticks64()` reads both words with interrupts temporarily masked
on the single CPU. This internal count is independent of RTC calendar time.
No high word is added to SystemInfo or SYS_TICKS.

`QuerySystemSnapshot(SystemSnapshot*)` calls SYS_SYSTEM_SNAPSHOT (0x166).
Both policies may read it without extra capabilities. EBX points to writable
output, ECX gives its capacity (at least 40 bytes), and EDX must be zero.
Invalid capacity, flags or addresses return S_INVALID without writing output.
Only the first 40 bytes are prepared and written. Success returns S_OK.

| Offset | v1 field | Type |
| --- | --- | --- |
| 0, 4 | size (40), version (1) | u32 each |
| 8 | ticks since PIT service began | u64 |
| 16, 20 | ticks_hz, page_bytes | u32 each |
| 24, 28 | low_published, low_free | u32 pages each |
| 32, 36 | high_published, high_free | u32 pages each |

The kernel prepares the output range before sampling. It reads the tick
counter and both pools under one interrupt guard, then copies the record
after restoring interrupts. Sampling uses allocator counters only. The
published counts cover managed memory, excluding reserved or inaccessible
pages. A page held by the file cache counts as used until it is freed.

StartInfo (24 bytes): size, version, policy, caps, features, reserved. This is a
query of immutable launch policy and current granted capability bits, not an
input request. It does not change the launch page or expose kernel pointers.
Arguments()/Executable() still use the original immutable startup strings.
CliInfo provides structured arguments through a separate query.

Feature bits: SYSTEM_INFO=1, STRICT_POLICY=2, START_INFO=4, COMPLETION=8,
BOUNDED_RUN=16 (retired), FILE_OBJECTS=32, PIPES=64, TERMINALS=128, CALENDAR=256,
WORKSPACE=512, LINE_EDIT=1024, ANON_MEMORY=2048, ANON_LAZY=4096,
THREAD_WAIT=16384.
`FEATURE_EVENT_WAIT=32768` advertises explicit blocking manual-reset event waits.
`FEATURE_THREAD_JOIN=65536` advertises argument-bearing threads and join/detach.
`FEATURE_RECLAIM=131072` advertises per-process reclaim priority queries and updates.
`FEATURE_PROCESS_GROUP=262144` advertises reclaim group mechanics; the former self-query is retired.
`FEATURE_PURGEABLE=524288` advertises discardable anonymous regions and pins.
`FEATURE_MPROTECT=1048576` advertises anonymous mapping protection.
`FEATURE_MPROTECT_RANGE=2097152` extends protection to page-aligned subranges.
`FEATURE_ANON_UNMAP_RANGE=4194304` advertises partial anonymous unmap.
FEATURE_PROCESS_CREATE=8388608 advertises generic creation and PID management. FEATURE_FOREGROUND_JOB=16777216 advertises parked creation, ContinueJob and WaitJob. FEATURE_PROCESS_FS=33554432 advertises INHERIT_FS, SYS_GETCWD (0x161) and SYS_CHDIR (0x162). FEATURE_STARTUP_VECTOR=67108864 enables the [92-byte create layout](process-management.md) with a shared 128 KiB argument and environment budget. FEATURE_SYSTEM_SNAPSHOT=134217728 advertises QuerySystemSnapshot. The current feature mask is 268427247. Clients detect features by testing individual bits.
These indicate implemented mechanisms, not grants to use every mechanism.
Unknown feature bits must not be interpreted as authority. Unknown syscalls
return S_INVALID. Add future syscall IDs before `SYS_CALL_END` in api.h.
Strict policy remains a default-deny allowlist.

## Reclaim priority

The kernel starts compatibility processes at 200 and independent strict
processes at 400. The trusted boot console host starts at -800. Interactive
clients with terminal-bound `CliInfo` have score 0 in the foreground and 200
after giving it up. The terminal changes those scores as part of its existing
foreground handoff. Higher scores are preferred for reclaim during critical
memory pressure. CPU scheduling is independent of the score. See [memory watermarks](mm-access.md#物理页水位与匿名回收).

`SYS_RECLAIM_SCORE=0x156` applies to the calling process. Compatibility
callers need at least one granted capability bit. Restricted or capability-free
callers receive `S_DENIED` before argument or output validation.

| Operation | EBX | ECX | EDX | Result |
| --- | --- | --- | --- | --- |
| `Query` | 0 | Writable pointer to an `i32` | 0 | Writes the signed score and returns `S_OK` |
| `Set` | 1 | New score, 0 through 400 | 0 | Returns `S_OK` for an equal or higher score, `S_DENIED` for a lower in-range score |

Invalid selectors, reserved arguments, output ranges or scores return
`S_INVALID`. Query uses the standard checked user copy and may return `S_NOMEM`
if preparing an anonymous output page fails. The SDK exposes
`QueryReclaimScore` and `SetReclaimScore`. Existing ABI layouts are
unchanged.

## Process groups

`SYS_PROCESS_GROUP=0x157` is retired and returns S_INVALID under both policies. Group identity is kernel-owned and checked through trusted host observation.

Independent launches use their full PID as the group ID. This includes ordinary
kernel launches, host-managed runs, and each new interactive session root.
Ordinary children created with `SYS_PROCESS_CREATE` inherit the caller's group and start at the
caller's reclaim score plus 100, clamped to 0–400. Interactive commands start a new group with their own full PID; ordinary descendants inherit that job group. Terminal foreground scoring remains independent of CPU scheduling.

Group IDs remain stable if the original process exits. Full PID generations keep
remaining group members separate from later occupants of the same process slot.
Process groups participate in reclaim, foreground ownership, Ctrl+C cancellation,
suspension and continuation. Process completion remains distinct from job completion.
See [memory watermarks](mm-access.md#物理页水位与匿名回收).

## Thread-level waiting

### Manual-reset events

Legacy `SYS_EVENT_WAIT=0x115` remains a nonblocking query: read right 1 is
required; clear returns S_AGAIN and set returns S_OK. Its unused arguments
retain their legacy behavior. `SYS_EVENT_SET` requires write right 2; a nonzero
value sets the state and broadcasts queued event waiters, while zero resets it.
Success does not consume or reset the event.

`SYS_EVENT_WAIT_BLOCK=0x151` uses EBX=owned event handle, ECX=timeout in ticks
(0..60000, zero means indefinite), EDX=0. Invalid timeout/reserved arguments
return S_INVALID before handle lookup. Invalid, stale, wrong-type or non-readable
handles return S_BADHANDLE. A pre-set event returns S_OK immediately. Otherwise
only the calling thread parks using the common generation-keyed wait queue.
Strict and compatibility callers may use this local mechanism; no cross-process
handle lookup or new delegation is provided. Old syscall numbers and query
structure layouts are unchanged.

Notification permits a retry under the waiting process's address space. Reset
before retry causes the wait to resume with its original deadline. Expiry is
checked before retry, returns S_TIMEOUT and does not alter the event. Closing
the exact local waiting handle completes that wait with S_BADHANDLE, including
an already-notified wait; closing another duplicate does not cancel it.
Exit, cancellation and faults revoke all associated queue/timer membership.

The C++ SDK exposes `pavonis::event::create`, `set`, `query`, `wait(handle, timeout=0)`
and `available` in sdk.h. `available` checks FEATURE_EVENT_WAIT; `wait` is one
kernel call and has no polling fallback on older kernels.

### Other blocking mechanisms

`FEATURE_THREAD_WAIT` advertises opt-in blocking for pipe transfer, terminal
I/O and owned completion results. FEATURE_FOREGROUND_JOB adds WaitJob. The SDK
exposes `StreamReadBlocking` and `StreamWriteBlocking` for pipes and
terminal byte transfers, `TerminalReadBlocking` for direct terminal byte
reads, `TerminalWaitInput` for event or byte readiness, and `WaitProcess`
and `WaitJob` for process and job results. The timeout range is 0..60000 guest
ticks. Explicit blocking calls use zero for an indefinite wait. The
`stream.h` bounded helpers use zero for an immediate attempt.

The scheduler parks the calling thread and retries a signaled operation under
that thread's address space. Finite waits retain their deadline across retries.
See the [pipe](stream-pipes.md#opt-in-blocking-pipe-calls),
[terminal](terminal-sessions.md#blocking-byte-reads), and
[foreground job](interactive-runs.md) contracts for their selectors and wake conditions.

## Argument-bearing threads and join/detach

Call numbers `0x111` and `0x112` are retired. The initial main
thread has no joinable TID. The thread calls below are available to strict
processes and operate within the calling process.

| Call | Registers / result |
| --- | --- |
| THREAD_CREATE=0x152 | EBX=ThreadCreateSpec pointer, ECX=28, EDX=0; positive TID or S_* |
| THREAD_JOIN=0x153 | EBX=TID, ECX=ThreadResult pointer; EDX>=16 for nonblocking join, or EDX=THREAD_JOIN_BLOCK_FLAG=1 and ESI=timeout for blocking join |
| THREAD_DETACH=0x154 | EBX=TID, ECX=EDX=0 |
| THREAD_EXIT_CODE=0x155 | EBX=signed 32-bit code, ECX=EDX=0; does not return on success |

ThreadCreateSpec consists of seven u32 fields: size=28, version=2, entry,
argument, trampoline, flags, stackBytes. stackBytes is zero (default 16384) or
a page-aligned value from 4096 through 1048576; version 1 is rejected. ThreadCreateFlags is a u32 enum class: Joinable=0,
Detached=1; unknown flags are rejected. Entry and trampoline must point within the file-backed RX range on a mapped, read-only user page of the caller's executable Image VMA.
Argument is opaque; the kernel does not
dereference it. Invalid pointers, sizes, versions or reserved values fail
before publishing a thread. Stack preparation or record-allocation failure
rolls back pages and does not consume a TID.

For exclusive stack top T, the kernel prepares `[T-12]=0`, `[T-8]=entry`,
`[T-4]=argument`, then starts at the supplied trampoline with ESP=T-12. The
current compiler contract requires 4-byte alignment. The SDK's C ABI
`pavonis_thread_start` calls `int entry(void*)`, sends its return value to
THREAD_EXIT_CODE, and terminates the process with an error if that syscall
unexpectedly returns. Each worker stack reserves the requested size (default 16 KiB), initially backs only
the top page, and fills further pages on demand. Resident worker stack pages share
the anonymous resident quota and contribute to ProcessInfo.pages. Background
processes cannot create threads at global Low/Critical watermarks. Each stack has a 16 KiB Guard
VMA directly below it with zero permissions and no page-table mappings.

ThreadResult consists of size=16, version=1, tid and signed code. Both blocking
and nonblocking join consume a completed result exactly once, only after the
entire output has been validated and copied. Live nonblocking join returns
S_AGAIN without changing output or claiming the target. Blocking timeout
is 0..60000 ticks, zero indefinite; timeout returns S_TIMEOUT without consuming
the result. Expiry takes precedence over retry, including for a thread that was
notified before its deadline but has not yet retried the operation.

Only one blocked join consumer may claim a target. Other join attempts or
detach return S_BUSY while that claim exists. A timed-out, canceled or failed
join releases the claim; output is revalidated on retry, so unmapping it does
not lose the target's result. Self-join and joining an active detached target
return S_INVALID. Stale, foreign, consumed or invalid TIDs return S_BADHANDLE.
Detaching a live joinable target discards its future join obligation; detaching
an exited target consumes its record. Repeated detach of a live detached target
is S_INVALID; after reclamation the old TID is stale.

Joinable exit immediately releases the stack and guard ranges and retains an EXITED record
in its global thread slot without a private Object or user handle. The record is
freed by successful join, detach, or process reclamation. Detached exit
reclaims the slot directly. Records count against both the global and per-process thread quotas but
not as live execution: the last live thread ends the process even if records
remain, with its explicit exit code. SYS_EXIT
still ends the whole process. Exit, kill and fault cleanup revoke all claims,
queues, timers, records and mappings.

TIDs are positive `(generation << 11) | (slot + 1)`, with 1024 global slots
and independent nonwrapping 20-bit generations. Failed reservations consume no
generation; a slot is retired after its last generation is released. Default
policy is 64 records per process, including the initial thread and EXITED
records. Initial and kernel threads use the same creation core and receive
internal TIDs but cannot be joined. No self-TID query is exposed.

SDK namespace `pavonis::thread` provides `create`, `query`, `join`, `detach`, `exit`
and `available`. `query` is a nonblocking join and consumes success, not a peek.
`create` uses the SDK trampoline and defaults to Joinable; `join` defaults to
an indefinite wait. No polling fallback or POSIX compatibility layer is added.

## Anonymous memory

`FEATURE_ANON_MEMORY` advertises anonymous mapping. Both strict and compatibility
processes may use it for their own address space. With `FEATURE_ANON_LAZY`, a
successful map reserves virtual addresses and charges the per-process quota.
Each page gets private zero-filled backing on first access. Kernels advertising
only `FEATURE_ANON_MEMORY` allocate and zero the entire mapping up front.

- `SYS_ANON_MAP` (`0x14e`) takes the requested byte count in EBX. The kernel
  rounds up to 4096 bytes and chooses a page-aligned base in
  `[0x80105000, 0xFF800000)` first, then in `[0x40000000, 0x80000000)`
  while avoiding the loaded image. `[0x80000000, 0x80105000)` stays reserved
  for arguments and the initial main stack. Worker stacks use dynamic gaps.
  EAX contains that nonzero base on success. EAX
  values `0xffffffe0` through `0xffffffff` encode errors `-32` through `-1`.
  A successful address may use bit 31. Keep user space below the reserved
  encodings when changing the address layout.
- `SYS_ANON_UNMAP` (`0x14f`) takes the original allocation base in EBX and
  releases every remaining fragment of that allocation, returning `S_OK`.
  A released address may be reused by a later map.
- Both calls require ECX and EDX to be zero. Invalid inputs, including zero
  map size, rounding overflow, and unknown or interior unmap addresses, return
  `S_INVALID`. The default per-address-space policy permits 128 live allocations and 512 anonymous
  fragments. Allocation records have independent 64-bit identities; these limits
  are policy values rather than representation limits. `ANON_MAX_BYTES` is the
  ABI request bound, 3,212,836,864 bytes (`USER_END - USER_BASE`).
  `ANON_PREFERRED_BYTES` separately describes the 2,138,898,432-byte preferred area.
  Total reserved and resident anonymous pages have separate policy limits,
  each defaulting to the layout's anonymous-page capacity. A request must fit
  in one allowed contiguous gap; the fixed argument/stack area still divides
  the space. Allocation, reservation, gap, fragment or VMA metadata exhaustion
  returns `S_LIMIT`. Whole-allocation release requires no new metadata allocation.

SDK `AnonMap` returns raw `u32` bits. `AnonMapStatus` returns `S_OK` for a
successful result or the decoded error, including reserved encodings. When it
returns `S_OK`, use the original bits as the address. `AnonUnmap` returns an
ordinary signed status. Use these APIs for page-aligned reservations or page
protection. The SDK heap provides
16-byte-aligned allocations. Small allocations share slabs, and large allocations
have independent anonymous mappings. Retained empty slabs occupy reserved virtual space.
A large allocation also needs room for its heap header.

- `malloc` returns null for a zero size or a reservation failure. The bytes it
  returns may contain previous contents.
- `calloc` returns null for zero size, multiplication overflow or reservation
  failure. On success it zeroes the requested bytes.
- `realloc(NULL, n)` allocates. `realloc(p, 0)` releases `p` and returns null.
  If the requested size fits the existing capacity, the pointer stays in place.
  Moving growth preserves the existing bytes. Failed reservation preserves the
  original allocation.
- `malloc_size` returns the size-class capacity for a live small allocation or
  the recorded payload size for a live large allocation. A null pointer returns zero.
- `free(NULL)` is a no-op. Pass live SDK heap allocation addresses to `free` and
  `realloc`. A freed address may remain mapped while its slab is in the heap cache.

The heap serializes metadata across threads. Callers coordinate concurrent access
to, resizing of, and release of the same allocation. Pages get backing on first
touch, so physical exhaustion may fault during zeroing or copying as well as during
later use. Process teardown reclaims the remaining regions on exit or fault.

Syscall user-buffer preparation checks the
entire requested range for read or write permission before reading or writing
it. Nested request pointers are prepared before operations consume input, write
files, or publish handles or results. Bounded strings are read through their
first NUL, including a NUL at the end of a mapped page. An invalid range returns
`S_INVALID`. With lazy mappings, syscall preparation validates the full range
before allocating missing pages. Eligible preparation-only calls may suspend
for bounded page or page-table recovery before returning `S_NOMEM`; calls without
restart admission keep their existing error contract. Object waits keep the same
absolute deadline, object generation and join consumer claim across this memory
substage, relinquish notification tickets, and recheck conditions after recovery.
Reaching the anonymous resident-page policy limit returns `S_LIMIT` immediately
and does not enter physical-memory recovery. Preparation failure does not
consume input, modify the file or write output.
See [memory recovery admission](mm-access.md#物理页水位与匿名回收).
Any pages already prepared remain owned by the mapping and are reclaimed on
unmap or exit. If first touch still cannot be satisfied after any eligible
reclaim retry, the process exits with `PROCESS_FAULTED`, vector 14. Protection violations
and references outside live regions follow the usual fault path. Program images,
argument pages and thread stacks still receive backing at creation.

### Anonymous mapping protection

`FEATURE_MPROTECT=1048576` advertises `SYS_MPROTECT=0x15b` for both policies.
EBX is the base, ECX is the byte count and EDX is 1 (read) or 3 (read/write).
Kernels with `FEATURE_MPROTECT_RANGE` accept any page-aligned base and nonzero
page-multiple length covering live pages of one anonymous allocation. On kernels
with only `FEATURE_MPROTECT`, pass the original base and full rounded length.
The SDK exposes `pavonis::mprotect` and `MemoryProtection`.

Success returns `S_OK`, including an unchanged permission. A range that crosses
a hole or allocation boundary, or includes discardable, locked or purged pages,
returns `S_INVALID`. The kernel splits fragments as needed and coalesces adjacent
fragments of the same allocation when their permissions match. Fragment budget
or metadata exhaustion returns `S_LIMIT` and leaves the mapping intact.
Protection and unmap transactions validate and reserve metadata before commit,
with the whole address space gated across batches. Commit does not allocate.
Only the initiating thread receives the final syscall result; sibling threads
may resume first and observe the committed permissions.
Protection preserves contents, reservation size and residency. Resident and lazy
pages follow the same write permission. A prohibited user write faults with
vector 14. Syscall buffer preparation rejects prohibited output before consuming
input.

### Partial anonymous unmap

`FEATURE_ANON_UNMAP_RANGE` advertises `SYS_ANON_UNMAP_RANGE=0x15c` for both
policies. Pass the page-aligned base in EBX, a nonzero page-multiple length in
ECX and zero in EDX. The SDK exposes `AnonUnmapRange(base, bytes)`.
The range must lie within a permitted anonymous layout interval and contain only contiguous
ordinary anonymous pages of one allocation. A hole, another allocation,
the original base page, or discardable, locked or purged pages cause `S_INVALID`.
Fragment budget or metadata exhaustion returns `S_LIMIT` and preserves the mapping.

Success returns `S_OK`, frees the backing pages present in the range and releases
the range's virtual quota. A subsequent first-fit allocation can reuse the hole
independently. `AnonUnmap` on the original base releases the remaining fragments
of the original allocation. When a blocked read retries, it checks the current
mapping and its write permission. A hole or read-only replacement yields
`S_INVALID` and leaves input queued. A writable replacement can receive it.

### Discardable anonymous memory

Both policies may manage their own anonymous regions. All operations take the
original allocation base in EBX and require EDX to be zero.

| Syscall | ECX | SDK |
| --- | --- | --- |
| `SYS_ANON_PURGEABLE=0x158` | 0 clears the designation, 1 marks discardable, 2 queries contents | `AnonSetPurgeable(base, enabled)`, `AnonQuery(base)` |
| `SYS_ANON_LOCK=0x159` | 0 | `AnonLock(base)` |
| `SYS_ANON_UNLOCK=0x15a` | 0 | `AnonUnlock(base)` |

Marking requires a single writable fragment. The first mark leaves the region
unlocked. Locks are counted across threads,
and any outstanding lock prevents pressure-driven discard. Locking or
unlocking a regular region, an unmatched unlock, invalid arguments, and
unknown or interior bases return `S_INVALID`. A lock at the 65535 limit
returns `S_LIMIT`. Clearing the designation or unmapping a locked region
returns `S_BUSY`.

`AnonQuery` returns `S_OK` for content that has not been discarded and
`S_CHANGED` after discard. Residency is still lazy. Discard retains the
reservation and quota charge, and later accesses get fresh zero pages. The
loss status persists across new page allocations and across clearing the
designation. To use a cache, lock before checking and reading it. If the
query returns `S_CHANGED`, rebuild the cache under the lock and mark it again
to acknowledge the rebuild. Marking an already discardable, discarded region
while unlocked returns `S_BUSY`. Threads coordinate their own data writes and
hold the lock through any syscall that uses the cache buffer.

## XQTB image layout and physical pool

XQTB uses static i386 ELF32 ET_EXEC. The first page contains the program headers
and a PT_NOTE with owner Pavonis (including the NUL), type 1 and ABI version 1.
The RX segment starts at 0x40000000. An optional RW segment can consist of BSS alone.
SystemInfo.image_bytes reports the 1 GiB virtual window below 0x80000000.
File offsets are checked against the u64 file size. The loader populates pages containing file bytes,
zeroes the remaining bytes of the last such page and reserves whole BSS
pages for first use. Both user faults and kernel copies can populate them.
The fixed main stack and BSS count toward resident memory when backed.

The loader places the read-only argument page at
`0x80000000` and the main stack top at `0x80105000`. The main stack starts at `0x80005000` above a 16 KiB guard. Only the top page is present at launch. Worker stacks and their
adjacent guards use the AddressSpace dynamic gap search, with fallback below parameters. Anonymous allocation
prefers the region after the stacks through the supervisor KMAP boundary, and
falls back below the fixed argument address. Only the fixed argument/main-stack window stays reserved; released worker
stack ranges become available to the dynamic gap search. The repository linker script emits
version 2 for each application and probe.

The kernel publishes E820 RAM above 64 MiB after switching to its formal
supervisor page tables. The identity window ends at the guarded kernel-stack area below 1 GiB;
XQTB user addresses begin at 1 GiB. Pages marked unavailable, boot reserves and allocator metadata
stay outside the pool. Development, release and acceptance VMs default to 4096 MiB
and one virtual CPU, verified with QMP. Non-PAE manages only usable pages below
4 GiB. ShellBridge-only read-only probes inject allocation failures
for their own page directories; ordinary kernels contain no injection backend.

## Trusted selection and old application compatibility

PROCESS_COMPAT=0 retains existing behavior. ShellBridge `run` without `-s` selects compatibility policy; the boot Shell and
interactive tools use strict policy. Compatibility caps=0 applications retain their old public read APIs;
caps=0 alone must not be described as a confidentiality sandbox.

PROCESS_STRICT=1 is selected only by trusted kernel launch code through
process_launch_strict(path, args). It grants caps=0. ShellBridge exposes `run -s native.xqtb [argument]` to select strict launch.
Its `run native.xqtb [argument]` selects compatibility launch. Policy cannot be selected by filenames, manifests,
argument strings or writable copies of an executable. The normal XQTB loader
still validates the resolved image; the strict entry has no legacy Ring 0
executable fallback. A launch response still reports creation, not final exit.

The strict syscall allowlist is defined by `strict_call` in
`src32/task/process.cpp`. It includes public queries, local process and thread
operations, Event, anonymous memory, and explicitly authorized objects.
Directory, file, staging, pipe, completion and stream operations require the
corresponding handle rights. `SYS_TERMINAL` also checks session authority,
including denial of CREATE for strict callers. ProcessCreateSpec explicitly delegates directory grants and pipe endpoints.
Pointer, object-type and resource checks apply to both policies.

Strict policy rejects live calls outside the allowlist with `S_DENIED` before
any operation-specific side effect or user-buffer access. This covers ambient
file access, Sync, process enumeration and management, and launches
via CreateProcess. The same checks apply to launches through
aliases or writable copies.

The strict policy confines processes launched with `PROCESS_STRICT`.
Directory access depends on explicitly granted handles.

## Completion objects

`SYS_PROCESS_RESULT=0x132` remains the wait/query operation. ProcessCompletion is
version2,72bytes; GetProcessResult copies exactly that prefix and leaves larger
capacity tails untouched. EDX=1 waits for a process and EDX=3 waits for a direct job via its leader. Both accept ESI timeouts of 0..60000 ticks.
Timeout leaves output and child unchanged; closing the exact waited local handle
returns S_BADHANDLE only to that observer. Results remain repeatable.

Completion objects carry only WAIT. ManageProcess uses a full PID and checks
parent/session manager authority. Cancellation has code0; normal exit retains
the program's signed code and faults retain their vector. CPU fields, quotas,
publication and adoption semantics are defined in [process management](process-management.md).

PIDs are opaque positive integers, `(generation << 7) | (slot + 1)`:
64 slots, a persistent nonwrapping 24-bit generation per slot, and zero reserved.
A failed launch reservation does not consume a PID. A slot becomes reusable only
after execution resources, wait nodes and ownership are released. Historical
completion records retain their original full PID; they never rebind a reused slot.
At the last generation the slot retires; unavailable slots return `S_LIMIT`.
Object generations are independent 32-bit per-object-slot counters. Handles keep
`(cookie << 8) | (slot + 1)`, with 23-bit cookies allocated globally per low-byte
slot and balanced across eligible free slots. Neither table teardown nor PID reuse
resets these counters. See [identifier lifetime](identifier-lifetime.md) for budgets.

No CAP_MANAGE or arbitrary PID control is granted by this API.

Publication of completion occurs after owned handles, image pages, page tables
and kernel/thread stacks, including nested object destruction, are reclaimed.
Cleanup is incremental; failed startup may return before its unpublished slot
is reclaimed, without consuming a PID generation. Address-space maintenance
may delay resuming an object wait; its original deadline remains absolute,
and notifications never copy into a gated address space.
The small immutable record survives
execution-slot reuse, until its last observer closes. Handles retain the
existing generation/cookie checks; PID is diagnostic, not observation authority.

Closing an observer, normal observer exit or observer fault does not cancel a
running child. The child owns one execution reference, released after cleanup;
if no observers remain the record then disappears automatically. A running
orphan still consumes a slot/record until it terminates. Completed records with
observers cannot be silently evicted: a full pool rejects new tracked launches.
Untracked old launches do not consume completion records. Job supervision and
disconnect cancellation are part of managed runs.

Nonblocking result queries return S_AGAIN while pending. The SDK uses explicit
blocking waits; the kernel suspends the calling thread on its own kernel stack.
Wakeups recheck the condition and prepare user buffers again, keeping the original
absolute deadline. Closing a waited handle takes effect without waiting for the
sleeping thread to release an object reference. Terminated threads unwind in the
kernel and never return to user mode.
ShellBridge `run` reports creation.
The v2 managed protocol streams output and reports the final result.

## Verification

Run repository-root `regression.ps1 -Suite policy`. The poltest.xqtb probe executes in actual
CPL3, checks fixed wire layouts, output canaries, invalid capacities/flags,
readonly/guard-page output, every denied legacy entry, meaningful private-file
and deputy requests, spawn downgrade routes, local events/rights/threads and
immutable policy. The host checks actual completion/fault counters, PID cleanup,
resource recovery and a subsequent compatibility launch. Select other affected
interfaces according to the [module guide](../tests/TESTING.md).

SYS_CALENDAR=0x14b provides a versioned 32-byte read-only RTC calendar query in both policies. See [shell-tools.md](shell-tools.md) for the ABI and failure rules.

SYS_WORKSPACE=0x14c is restricted to the kernel-started console host. SYS_DIRECTORY_COMMIT=0x14d requires an owned directory handle with COMMIT. See [workspace-shell.md](workspace-shell.md).

## Native text console

SYS_CONSOLE=0x150 is restricted to the conhost process created by the trusted kernel boot entry. Strict processes, writable copies and ordinary launches of conhost receive S_DENIED. EBX=0 reads one decoded PS/2 key (ECX=EDX=0, zero means no input). EBX=1 is retired. EBX=6 queries and EBX=7 binds a 28-byte ConsoleView. EBX=8 submits a 56-byte ConsoleRegion with at most one page of logical cells. ECX points to the descriptor and EDX must match its size. EBX=2 waits for console work with a 24-byte ConsoleWaitRequest at ECX and EDX=24. See [text-console.md](text-console.md).

用户缓冲区准备、部分匿名页驻留与复制失败的内核契约见 [mm-access.md](mm-access.md)。

ProcessInfoV2大小168，保留152字节前缀协商，追加调度类别/最高有效级别/级别总数；见task-subsystem.md。SYS_RECLAIM_SCORE沿用0x156及原权限/数值语义，仅改名。

完成记录 ProcessCompletion v2 仍为 72 字节。偏移 24 的 detail 低 31 位（PROCESS_DETAIL_MASK）为 0 无附加原因、1 OOM、2 栈保护区故障。仅最终作业结果可叠加 JOB_INPUT_CANCELED（0x80000000）。PROCESS_STOPPED 单独解释 STOP_*，详见[作业控制](job-control.md)。偏移 28 为 fault_eip，仅 PROCESS_FAULTED 填写。普通分配返回错误不等于进程OOM终止。RunSpec/RunLimits/RunResult 仅属 run_protocol.h 私有测试通道。

Stage 10.2 C: SystemInfo.max_file is reserved zero. File v2 retains its
65536-byte per-request I/O limit and u64 offsets. image_bytes reports the executable address window. All builds use ext2; see ext2-startup.md.

`SYS_UI_LANGUAGE` retains its historical number and returns `S_INVALID` under both compatibility and strict policies. The GUI language table and `UiLanguage()` SDK wrapper have been removed.

## Conditional file operations

SYS_FILE_CONDITION (0x167) takes an explicit handle, a user address and a byte size. With 16 bytes, a directory with FS_LOOKUP returns VolumeStamp (u64 mount, u64 sequence). With 32 bytes the kernel copies ConditionalFileRequest (the stamp followed by u32 operation, arg, bytes and zero reserved), then dispatches the original OPEN_AT, FILE_WRITE_AT, FILE_PUBLISH or REMOVE_AT request using the supplied handle and two arguments. CWD pseudo-handles are rejected. The original result and grant rules still apply.

The [volume condition](vfs-core.md) is checked only on a mutation. A successful no-op, such as opening an existing directory without exclusivity, does not establish a successor. Use SDK Conditional only for exclusive creation, positive-length writes, initial publication and removal. A conflict yields S_CHANGED, a different mount S_CROSSDEV and sequence exhaustion S_LIMIT. Stop on any failure.
