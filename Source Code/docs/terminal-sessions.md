# Text sessions

The kernel brokers input, output and foreground ownership for text sessions.
The [console host](text-console.md) uses the session controller to launch and
serve the Shell. See [interactive startup](interactive-runs.md) for atomic
terminal binding at process launch.

## Authority and lifecycle

A compatibility frontend creates a session and holds its control handle.
CreateProcess binds the root program with control and request_id=0 before
publishing its first thread. The root uses PROCESS_NEW_JOB with control=0
and request_id=0 for commands. TerminalCurrent and standard streams are
installed atomically at creation; no post-launch attachment is needed.
Completion handles grant observation only. Former terminal operation 3 is
reserved and returns S_INVALID; its SDK wrapper and test-only binding path
have been removed.

Controllers can feed text/events, resize, drain output and cancel only that
session's foreground job. Strict tasks cannot create controls. Client handles
cannot impersonate controllers. Clients are PID-bound and job clients may write from the background.
Background nonblocking reads return S_AGAIN. Blocking reads, input waits
and mode changes suspend the job until foreground access is available. Metadata queries on an owned client remain permitted.
No arbitrary client/control inheritance or global keyboard access is provided.

Switching foreground clears pending input, the edit line, EOF and queued events,
and restores LINE|ECHO|PROCESSED (Shell handoff restores raw). Output history remains for the frontend to drain. Another
session's buffers/mode/size are independent. Command completion restores the
root client's foreground ownership. Failed creation rolls back pending
allocations and returns the error directly to the creating Shell.

The last client-object reference closes that process binding. A live job retains foreground ownership even when its leader client closes; only final member cleanup completes the job. Foreground changes broadcast to the actual clients in the group. Last controller close cancels all session members and resets input/mode. See [job control](job-control.md).

## Bounds and input/output

There are at most two live sessions, one metadata page each. An attached
client is a small kernel heap object that shares slab pages. Sessions use the
common process, object and handle limits. A session has 4096-byte input and output buffers, a
1024-byte uncommitted canonical line (including the newline), and 64 typed
events. Dimensions are 1..240 columns and 1..100 rows. Default mode is LINE|ECHO|PROCESSED.

TEXT feeds accept <=256 bytes atomically. In LINE mode, data is withheld until
newline; backspace/delete removes the last UTF-8 byte sequence from the edit
line. Input is transported as bytes, not validated/normalized Unicode. EOF
commits an unfinished line, then reads return 0 after draining. The root Shell starts a new input cycle by posting an editable frame after an EOF warning. The root Shell starts a new input cycle by posting an editable frame after an EOF warning. RAW mode exposes
bytes immediately, including NUL. Mode changes with a partial edit line return
S_BUSY so no input silently disappears. RAW ECHO appends the original input
bytes. Canonical ECHO appends accepted text and effective backspaces only:
backspace at an empty edit line emits nothing, and DEL becomes byte8. This
prevents erasing a prompt. A frontend owns presentation of these echo bytes.

When committing input or echo cannot fit, feed returns S_AGAIN and changes
nothing. An overlong edit line returns S_LIMIT without mutation. Output writes
accept a fitting prefix and return S_AGAIN when full. Frontends must drain it.
No escape sequence, command or drawing interpretation occurs here.

KEY is a typed event only in RAW mode. RESIZE queues an event and changes size
only if the event can be queued; full event queues return S_AGAIN. EOF is also a
typed event and repeat feed is idempotent. HANGUP marks the session closed even
when its event cannot fit. Buffered input remains readable; thereafter clients
get S_CLOSED, distinct from EOF=0. Event polling can likewise return S_CLOSED once
queued events are consumed. Controller drain returns 0 when closed and empty.
Client zero-byte I/O validates ownership then returns 0 without probing closure.

The frontend reports Ctrl+C as TERM_KEY/value3. PROCESSED normally cancels the foreground group. With CAPTURE it delivers Ctrl+C and Ctrl+D as KEY 3 and 4. Explicit TERM_CANCEL still cancels a processed group. Ctrl+Z still suspends it. When the leader exits with members remaining, CAPTURE is removed and PROCESSED is restored. See [job control](job-control.md).

## Wire ABI

FEATURE_TERMINALS=128. See [os-interface.md](os-interface.md) for the feature mask. SYS_TERMINAL=0x14a:
EBX=TerminalRequest*, ECX=24, EDX=0. Six u32 fields: op, handle, buffer, bytes,
value, extra. All unused request fields must be zero, except zero-length I/O
ignores its data pointer and queries ignore capacity beyond the defined output.
Handles are local and opaque. Wrong/stale/type/rights handles return S_BADHANDLE;
invalid memory, dimensions, operation, event, mode or reserved arguments
S_INVALID, quota S_LIMIT, allocation S_NOMEM. Operations 12 through 16 are retired.
TerminalInfo v2 separates input_epoch (input reset) from layout (initially 1).
Only FEED_INPUT can resize. Pass the expected layout in bytes and packed
dimensions in extra. A stale layout returns S_CHANGED. Equal dimensions are
a no-op. A changed size publishes the successor layout as the RESIZE event
value, or returns S_LIMIT at exhaustion. Local display changes wait for old
output and pending edits to drain. Retry S_AGAIN via CONSOLE_INPUT_RETRY.
Screen writes carry both guards and revalidate on wake. Stale drawing returns
S_CHANGED. Already accepted stream bytes are consumed in order.

Decoded blocking requests retain their normalized TerminalRequest across
buffer-preparation OOM and resume through the existing object-wait retry. Memory
recovery preserves the original deadline and relinquishes the notification ticket;
close/foreground broadcasts still reach the waiting request. Handoff broadcasts
are issued before registering the memory observer, preventing EOF from repeatedly
waking the same request and bypassing its recovery limit. Outer request-copy OOM
keeps its existing error contract. See [memory waits](mm-access.md#对象等待的内存子阶段).

| op | Name | handle | buffer / bytes | value / extra |
| --- | --- | --- | --- | --- |
| 1 | CREATE | 0 | 0 / 0 | width / height; returns control handle |
| 2 | CURRENT | 0 | 0 / 0 | 0 / 0; returns client or S_NOTFOUND |
| 3 | retired | — | — | S_INVALID |
| 4 | FEED | control | TEXT bytes / length, otherwise 0 / 0 | event type / event value |
| 5 | INFO | either | TerminalInfo* / capacity >=36 | 0 / 0 |
| 6 | MODE | client | 0 / 0 | mode flags / 0 |
| 7 | READ | client | data / capacity <=4096 | 0 / 0, or TERM_READ_BLOCK / timeout ticks |
| 8 | WRITE | client | data / length <=4096 | 0 / 0 or expected layout / input epoch |
| 9 | DRAIN | control | data / capacity <=4096 | 0 or TERM_DISPLAY / 0 |
| 10 | EVENT | client | TerminalEvent* / capacity >=16 | 0 / 0 |
| 11 | READY | client | 0 / 0 | 0 / 0; returns stream readiness mask |
| 22 | WAIT_INPUT | primary foreground client | 0 / 0 | 0 / timeout ticks |
| 23 | FOREGROUND_INFO | primary foreground client | TerminalInfo* / capacity >=36 | 0 / 0 |
| 24 | FOREGROUND_MODE | primary foreground client | 0 / 0 | mode flags / expected input epoch |
| 25 | FEED_INPUT | control | 0 / expected input epoch or layout for RESIZE | TEXT, KEY, EOF or RESIZE / event value |

The [screen SDK](terminal-sdk.md) uses 23 and 24 to reject background
access immediately (S_DENIED). A stale epoch returns S_CHANGED. Operation 24
also accepts PROCESSED | ORDERED (4 | 8) with optional CAPTURE (16).
No other combination with CAPTURE is legal. Pending committed bytes and the
unfinished line become text events before queued events, including EOF
(KEY 4 under CAPTURE). Keep the first 64 events. ORDERED delivers each
text byte only as an event. FEED returns S_AGAIN if space is temporarily
insufficient and S_LIMIT for text longer than 64
bytes in this mode. Ordinary MODE keeps its original flag set.

### Display handoff

DRAIN with value 0 remains a byte stream. A display controller uses
TERM_DISPLAY (1) consistently on DRAIN and EDIT_VIEW. A positive-capacity
read stops before the next foreground boundary. At that position it consumes
one marker and returns S_CHANGED without copying bytes. Reset the decoder,
attributes and cursor visibility before the next read. Keep the scrollback viewport anchored.
Even an empty queue can carry a final marker. Console output readiness
includes that marker. EDIT_VIEW waits for preceding bytes and the marker.
Markers take no byte capacity. Multiple handoffs without intervening data
share a marker. Each session starts with an empty set.

### Input events

Event types: TEXT=1, KEY=2, EOF=3, HANGUP=4, CANCEL=5, RESIZE=6. RESUME=7 is generated only by the kernel when an ordered-input job regains foreground. Its value is the new input epoch and its dimensions describe the resumed terminal. FEED rejects this type. Alt with a printable US key uses 0x400 OR the unshifted ASCII byte, independent of Shift and Caps Lock. KEY uses extra
as its opaque key value; RESIZE uses (width<<16)|height. Others require extra=0.
Modes: LINE=1, ECHO=2, PROCESSED=4; zero is raw without echo. TerminalInfo: size=36, version=2,
width, height, mode, foreground group ID, closed, input_epoch, layout. TerminalEvent: type,
value, width, height. INFO/EVENT failure leaves output unchanged; query tails
remain untouched. Nonblocking empty reads/event/drain return S_AGAIN while live.

### Blocking byte reads

Committed bytes notify a FIFO reader, with remaining-input handoff after retry
completion or cancellation. EOF, hangup and foreground changes broadcast.
Notifications retain the original request and deadline; they do not copy bytes
to a user's buffer. The queue key includes the client object's generation, and
all queue/timer membership is revoked before thread or object-slot reuse.

The kernel supports opt-in waiting to TERM_READ. Set value to `TERM_READ_BLOCK` (1) and
extra to the timeout in guest ticks (0..60000). Zero selects indefinite waiting.
An empty, live read suspends the calling thread. Committed TEXT, EOF and hangup
wake readers, including hangup caused by closing the last controller. A partial
canonical line becomes readable on newline or EOF. KEY, RESIZE and edit events
remain on their respective event paths.

The kernel saves the request and revalidates its client handle, foreground
ownership and output range on wake. If another reader takes the bytes first,
the wait continues with its original deadline. A foreground change wakes the
previous foreground reader to recheck job ownership. Closing the exact local
client handle from a sibling thread completes the read with S_BADHANDLE.
Expiry returns S_TIMEOUT without writing to the destination. EOF, buffered
data and S_CLOSED follow the same ordering as a nonblocking read. Existing
interactive-shell cancellation on controller loss still applies.

### Waiting for events or bytes

`TerminalWaitInput` waits on a primary client handle for a queued terminal
event, readable bytes or EOF. It returns S_OK without consuming input. The
caller retries its existing EVENT and READ operations in that order. A
queued event or buffered bytes remain available after hangup. Once neither
is pending, hangup returns S_CLOSED. A background job rechecks input ownership. Closing the local handle returns S_BADHANDLE. The timeout is 0..60000 guest
ticks, with zero selecting an indefinite wait.

The root Shell may pass TERM_WAIT_JOBS as the third TerminalWaitInput
argument. Unreported group completion or suspension then also returns S_OK.
PollJob consumes one pending change. Background job reads and mode changes
follow the [job control rules](job-control.md).

Event-only changes wake input waiters. Byte commits, EOF, hangup and
foreground loss also notify byte readers according to their own readiness.
The kernel checks readiness and registers the wait under the same interrupt
boundary. If another thread consumes the condition first, retry keeps the
original deadline.

### Blocking terminal output

Generic StreamRead and StreamWrite accept requests through 65536 bytes.
For terminal clients only the first min(request, 4096) bytes are validated
and eligible for transfer. A parked call retries that same prefix with its
original deadline. Counts above 65536 return S_INVALID before dispatch.
Native TERM_READ, TERM_WRITE and TERM_DRAIN still reject more than 4096 bytes.

Flagged `SYS_STREAM_WRITE` on an authorized foreground or background job client transfers up to 4096
bytes per call and returns the accepted byte count. If the output queue is
full, only the calling thread parks. A controller drain wakes a writer
after taking bytes out. If space remains after a writer completes,
times out, or is canceled, another waiter can use it. Hangup and client
closure wake the affected writers to recheck
their handles and permissions.

Wakeup retries under the writer's address space and revalidates the source
buffer before copying. Partial progress returns to the caller.
Shell commands use `StreamWriteAll` without a time limit.
The optional bounded helper `StreamWriteAllFor` submits the remaining suffix using the original
deadline and reports accepted bytes even when the operation times out.

### Edit frame acknowledgement

On `TERM_EDIT` and `TERM_EDIT_STATUS`, `extra=TERM_EDIT_BLOCK` parks the
foreground root Shell while a frame is pending. The first operation retries
publication after the previous frame is acknowledged and revalidates its source
buffer on retry. The second waits until the published frame is acknowledged.
The controller acknowledges the matching serial after rendering. Redirecting
the foreground, closing the handle or hanging up the session also wakes the
affected Shell waiter. With `extra=0`, both operations retain immediate status.

## Verification

`regression.ps1 -Suite terminal` runs strict tasks against two independent
sessions. It checks raw and canonical input, echo, resize, foreground transfer,
backpressure, handle rights, bad user pointers, EOF, hangup and recovery after
fault or cancel.

`tests/host/test-terminal-waits.js <ShellBridge build directory>` checks blocking
raw, canonical and EOF reads, event-or-byte waits and blocking output on a
private guest disk. It also covers timeout, foreground changes, hangup,
controller loss, request snapshots, buffer unmap, handle close and wire checks.
The scheduler parks only the calling thread and resumes from its saved state.

Foreground binding additionally requires parent/session-manager authority and matching session membership; observer possession alone is insufficient. Control close ends all session members. See [process management](process-management.md).
