# Pipes and stream waits

Pipe endpoints use StreamRead and StreamWrite. Launchers can bind explicit
endpoints to a strict child's standard streams.

## ABI and quotas

`FEATURE_PIPES=64` advertises this API. Writes return `S_CLOSED=-12` when no
reader remains. Wait timeouts return `S_TIMEOUT=-13`.

| ID | Call | EBX | ECX | EDX |
| --- | --- | --- | --- | --- |
| 0x147 | PipeCreate | capacity bytes | PipePair* | output capacity >=8 |
| 0x148 | StreamReady | owned stream handle | 0 | 0 |
| 0x149 | QueryPipeLimits | PipeLimits* | output capacity >=32 | 0 |

PipePair is two u32 local handles: read, write. Success is 0; failed creation
leaves it unchanged. Reserve both objects and local handles transactionally;
even failure to allocate the second handle must release the first and all pages.
PipeCreate is allowed in either policy; it creates only process-local authority.

PipeLimits is eight u32 words: size=32, version=1, pipes=64, capacity=65536,
io_bytes=65536, timeout_ticks=60000, ready_flags=15, reserved=0. The pipe pool is
global. Choose a capacity in 1..65536, including non-powers of two.
Each pipe holds two of the 1024 object slots and allocates 1–16 low-memory
pages at creation. The ring wraps at the requested capacity, including within
the last page. The 64 largest rings together use 4 MiB plus metadata.
The Shell default (PIPE_DEFAULT_BYTES) is 65536 bytes. Seven rings in an
eight-stage pipeline occupy 112 low-memory data pages (448 KiB). At the
global limit of 64 pipes, ring data occupies at most 4 MiB. Host Run transport (RUN_PIPE_BYTES) stays at 4096 bytes.
The 4096-byte atomic write limit is independent of the default capacity.
Closing only one endpoint does not free a pipe held by its other endpoint.

Queries leave output unchanged on failure and leave capacity tails untouched.
Invalid capacities, flags, memory ranges or I/O lengths return S_INVALID;
wrong-type/stale/foreign/insufficient-rights handles S_BADHANDLE; exhausted
pipe/object/handle pools S_LIMIT; page allocation failure S_NOMEM. These limits
are bounds, not guarantees that allocation succeeds.

## Byte streams and endpoint lifetime

Blocking buffer preparation OOM uses the same memory recovery request as an
object-wait retry. The original deadline and endpoint generation remain intact;
the waiter hands its notification to another reader/writer before waiting for
memory. Closing the original handle is observed even while duplicates retain the
endpoint. Recovery rechecks the condition; a peer-close notification may finish
an empty read as EOF without allocating an unused output page. See
[memory wait contract](mm-access.md#对象等待的内存子阶段).

Read uses READ=1 and write uses WRITE=2, on distinct endpoint object types. Dup
retains the same endpoint and cannot reverse direction. A pipe does not retain
user pointers or run records. Only the last object reference closes an endpoint,
including all duplicate handles, pending startup references and child bindings.

While a full pipe still has a reader, closing one of several read handles leaves
the writer blocked with no readiness flags. Closing the last reader publishes
HANGUP and wakes the writer with S_CLOSED. The endpoint close notification
precedes storage reclamation. Both endpoint objects must release their shares
before the kernel can free the buffer and return the pipe slot.

- Read returns available bytes, possibly fewer than requested.
- Empty with a writer still alive returns S_AGAIN.
- After every writer closes, buffered bytes remain readable; drained Read returns
  repeatable 0 (EOF).
- A single write up to min(PIPE_ATOMIC_BYTES = 4096, capacity) transfers
  the entire request without interleaving, even across page and ring boundaries.
  If it cannot fit, a nonblocking call returns S_AGAIN without changing the ring.
  A blocking call waits for the whole request. Timeout or peer closure leaves
  no prefix from that request.
- Larger writes can still accept a prefix. For example, with one byte free
  in a four-byte pipe, a two-byte write must wait but a five-byte write can
  transfer one byte when no older writer is queued.
- With no remaining reader, a nonempty write returns S_CLOSED.
- A zero-byte call validates the handle and direction, then returns 0 without
  accessing a buffer or probing peer state. A closed handle is still an error.

Nonempty calls validate the entire supplied user range before changing the
buffer, with at most 65536 bytes requested per call and actual progress bounded
by the pipe. Failed validation cannot consume bytes. No NUL/UTF-8/newline
transformation occurs. Reads have no message boundaries. Atomicity does not
span separate writes, including SDK retries. Once admitted, a transfer does
not sleep before publishing progress in the single-CPU kernel.

## Explicit startup binding

ProcessCreateSpec accepts explicit terminal roles, pipe endpoints and
[directional file streams](file-objects.md#sequential-streams) for stdin/stdout/stderr.
File streams require a read capability for stdin and write or append for output.
Ordinary FILE handles cannot be bound directly. Merged stdout and stderr
share the same stream position while retaining independent child handles.
The terminal checks session, group and delegation rights, then creates a client
for the child. A control binding excludes all explicit roles. A direct job
keeps its session and primary client even with all three roles on pipes.
A zero role is unbound.
Each nonzero role requires the matching direction. The child is strict,caps=0.
See [creation](process-management.md) for executable and directory authority.
The [Shell's display builtins](user-shell.md#single-command-redirection)
borrow their output roles locally. They never prefill a pipe while the
downstream process is parked.

The launch transaction acquires endpoint references, then transfers them to
new child-local handles. It rolls back all acquired references on failure,
including a later binding or executable/loader failure. Stdout and stderr may
explicitly share a writer; closing one role must not close the other. No arbitrary
handle table is inherited, and directory delegation still requires DELEGATE.

Each PendingStream holds an object index plus one until installation. A successful
handle_open clears that entry. On a later failure child cleanup closes installed
handles and run_free releases only remaining entries. Of 255 child slots, startup
uses at most five (directory, primary terminal client and three roles). The
parent reserves one WAIT slot per creation. A reverse pipeline adds at most five
slots over the Shell's existing handles (leader WAIT, previous writer, next pair
and new WAIT). Slot exhaustion returns S_LIMIT before publication. Segment allocation failure returns S_NOMEM.

CliInfo v2 and its opaque in/out/err roles remain unchanged. Pipe endpoints use owned type/rights checks, so a child can use an explicitly received pipe or
one it creates locally. Knowing another process's handle number grants nothing.
StreamReady does not expose kernel pointers or the pipe's backing address.

The [host CLI](bounded-cli.md) uses three pipes per token. Input is preloaded and closed. The host drains both output streams before releasing the token.

Start every pipeline member before waiting, then close unused parent copies.
Otherwise retained readers suppress S_CLOSED and retained writers suppress EOF.
An observation handle does not keep a finished child's pipe endpoints open.
Exit, fault, owned cancellation, timeout and external kill use normal handle
cleanup; unread bytes survive writer exit while a reader remains.

## Readiness and bounded waits

File streams always advertise their permitted direction, including READABLE at
EOF. They have no peer or hangup. Both forms of StreamRead and StreamWrite
perform synchronous file I/O up to 65536 bytes. A pipe wait timeout does not
interrupt a disk operation. StreamRead returns zero at EOF. Zero-length
requests validate the direction but do not touch memory or move the cursor.

StreamReady returns a nonnegative bit mask: READABLE=1, WRITABLE=2, EOF=4,
HANGUP=8. Bit 16 is retired. For pipe readers, pending data sets READABLE; no writers sets
HANGUP, and when drained sets EOF|READABLE too. For pipe writers, WRITABLE
means a new one-byte write can proceed. A larger atomic write may still get
S_AGAIN. An earlier queued or notified writer blocks new arrivals even when
space remains. No readers sets HANGUP. Full/empty-but-connected can return zero.
Readiness queries never consume data.

`StreamWriteAll` requests up to STREAM_IO_MAX (65536 bytes) per call, retries
only the remaining suffix and returns S_CLOSED when the last reader closes.
Call boundaries matter for pipe atomicity. A large write-all does not guarantee
record boundaries between writers. The gcmd filters reuse their 64 KiB file
buffer for standard input and continue after every positive short read.

`user/platform/include/stream.h` supplies bounded helpers for pipe and terminal transfers
and for completion records. The caller suspends when a transfer is blocked.

- StreamReady(handle) queries readiness flags immediately.
- StreamReadFor/StreamWriteFor retry only S_AGAIN, returning the first actual
  transfer/EOF/error, including short positive progress.
- StreamWriteAllFor(handle, data, bytes, timeout, &written) uses one deadline
  across the whole bounded operation. It returns 0 only after every byte is
  accepted, and always records accepted progress even on error/timeout. Retry
  only the remaining suffix. It accepts total bytes <=65536.
- ProcessWaitFor waits on owned completion objects and preserves
  the output on S_TIMEOUT. A timeout leaves the process running. Authorized
  callers can request cancellation with ManageProcess(pid) and wait again.

Timeouts are 0..60000 guest ticks at the current 100 Hz. Zero permits an immediate
attempt; it is not an infinite wait. Unsigned elapsed differences handle tick
wrap within this bound. Persistent errors and closure return immediately.
Readiness is a hint. Another reader or writer
can consume the opportunity before the next syscall. Helpers do not reserve it.
CliWriteAll waits indefinitely for space and returns the byte count on success.

### Opt-in blocking pipe calls

Waiters use per-object-generation, per-operation FIFO queues. A writer at
the head needs its full atomic length or one byte for a larger write.
New writes cannot take its space. A timed-out or canceled head hands off
to the next eligible writer. A writer leaving for memory recovery or an
address-space gate gives up its turn and may have to queue again. Data/space
notifications select one waiter while that queue has no outstanding retry;
successful transfer, cancellation or timeout hands the opportunity onward if
resources remain. No bytes or space are reserved at notification time. EOF,
peer closure and object destruction broadcast. Wait records add no endpoint
references, so queue registration cannot suppress EOF. See
[task scheduling contracts](task-subsystem.md) for node and timer ownership.

SYS_STREAM_READ and SYS_STREAM_WRITE support blocking pipe and terminal
transfers. EBX holds the handle and ECX holds the user buffer. Set
`STREAM_BLOCK_FLAG` (bit 31) in EDX alongside the byte count (0..65536).
All stream types share this request ceiling. A terminal client prepares at
most the first 4096 bytes. Native terminal requests keep their own limit.
ESI holds the timeout in guest ticks (0..60000), with zero selecting indefinite
waiting. Calls without the flag ignore ESI and retain the existing behavior.
The flag also works for file streams, which retain synchronous file semantics.
See
[terminal transfers](terminal-sessions.md#blocking-terminal-output) for drain
and foreground wake conditions.

A flagged pipe or terminal call attempts the transfer first. On S_AGAIN the scheduler suspends
the calling thread. Opposite-end progress or final peer close makes it eligible
to retry. The scheduler rechecks the handle and the same bounded user range before
transferring. Another waiter may consume the available bytes or space first.
In that case the thread waits again with its original deadline. Once that
deadline expires, the call returns S_TIMEOUT without transferring bytes.
Closing the exact local handle from a sibling thread returns S_BADHANDLE to the
waiter even if a duplicate keeps the endpoint alive. Peer close follows the
normal drain/EOF and S_CLOSED rules.

The kernel retains the saved user registers and wait metadata across suspension.
Process teardown discards the wait and releases the normal handle references.
The `stream.h` bounded helpers use the remaining deadline for blocking and treat zero
as a single immediate attempt.

## Choosing the Shell capacity

The opt-in `tests/host/test-pipe-capacity.js` comparison uses the same
ShellBridge image, one virtual CPU and 1,048,749 verified bytes per trial.
The two-stage path has one producer and one consumer. The slow consumer
yields one tick per 64 KiB consumed. The eight-stage path adds six forwarding
threads and uses seven rings. These are threads in one process, so the
measurement excludes Shell parsing and program loading. It includes byte
generation, verification, wakeups and joins. The guest clock uses the kernel's
100 Hz TSC calibration. Each cell below gives median milliseconds and median
read/write wait registrations across three trials, with the order rotated.
Only the initial registration on S_AGAIN is counted for each blocked call.

| Path | Request | 4 KiB ring | 16 KiB ring | 64 KiB ring |
| --- | ---: | ---: | ---: | ---: |
| Pair | 4 KiB | 128.01 (256/224) | 66.17 (64/63) | 48.66 (17/16) |
| Pair | 64 KiB | 124.12 (256/247) | 56.27 (64/64) | 32.68 (16/16) |
| Slow | 4 KiB | 193.89 (240/241) | 162.67 (51/63) | 163.23 (0/16) |
| Slow | 64 KiB | 204.40 (240/246) | 163.38 (48/64) | 162.79 (0/16) |
| Eight stages | 4 KiB | 381.28 (1607/364) | 170.85 (448/64) | 118.66 (112/16) |
| Eight stages | 64 KiB | 449.74 (1526/484) | 132.57 (448/64) | 73.35 (112/16) |

All rings were allocated together. Excluding Run's three transport pages,
peak data pages were 1/4/16 per ring and 7/28/112 for the chain. Live pipe
pages returned to baseline after all 54 trials. The Shell uses 64 KiB rings
for throughput. With 64 KiB requests, the eight-stage chain took 45% less
time than with 16 KiB rings and used 336 KiB more low memory. The slow
reader saw little benefit from the larger rings. These results
describe QEMU build `regression-20261228-144112-cd46a963`. They are not
hardware performance guarantees or timing thresholds. The runner writes
`pipe-capacity-measurements.md` and the raw JSON beside its case report.

## Validation boundary

`tests/host/test-file-streams.js` connects three directory-free processes
using file streams and two pipes. It checks binary data, EOF, early sink exit,
upstream closure and reconstruction. Its separate Run check drains a 256 KiB
output and a one-byte marker in both directions with a 4096-byte input.

`pipetest.xqtb suite` runs in the `pipes` group. Its
cases cover exact memory/size/direction limits, short writes, tiny circular
buffers, multi-page wrap, concurrent atomic records, FIFO handoff, binary NUL,
quota, second-page and second-handle rollback, duplicate writer EOF,
explicit v3 startup and rollback, real concurrent 12289-byte transport through a
257-byte pipe, early reader close, stdout/stderr sharing, producer #UD, blocked
writer cancellation/timeout, runtime deadline/progress and synthetic tick wrap.
The host checks final results, intentional fault counts and object/page baselines.

The pipe-wait runner `tests/host/test-pipe-waits.js <ShellBridge build directory>`
uses a private guest disk. It covers blocked read and write,
final peer close, timeout, competing readers, local handle reuse, buffer unmap
and wire validation. It checks the free-page count after
each case and saves the result in `regression-report.json` under
`Build Output/dev/runs/regression-check-*`.

See [text sessions](terminal-sessions.md) for foreground and input ownership.
