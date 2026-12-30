# Streaming host CLI execution

ShellBridge launches a strict process with three ordinary byte pipes. Ring 3
callers use [CreateProcess](process-management.md) and explicit pipe endpoints.
RUN_START/RESULT/READ/LIMITS remain retired. The private launch descriptor
in run_protocol.h uses an absolute path, up to 16 arguments in 3072 bytes,
up to 4096 bytes of input, and an optional guest deadline.

The launch worker writes stdin and closes its writer before publishing the
child. The completion record holds references to three readers. The extra
stdin reader records how much input was consumed. The host pulls stdout and
stderr together while the process runs. Full pipes apply backpressure.
CliWriteAll waits for space and resumes after short writes. Raw nonblocking
StreamWrite callers must still handle S_AGAIN and partial progress.

There is no per-output total quota. Each retained token uses three of the 64
shared pipes and one of 255 owner handles, allowing at most 21 simultaneous
tokens when other users are idle. Process, object and memory limits also apply.
Releasing a token cancels a live child and drops observation. The last completion
reference releases its readers, including after cancellation and lease expiry.

RunLimits is eight u32 words (32 bytes, version 2, theoretical token limit,
argument count, argv bytes, stdin bytes, single I/O bytes and maximum timeout).
RunResult is 96 bytes. The 72-byte ProcessCompletion is followed by u32
input consumption and incomplete flag, then u64 stdout and stderr totals.
Reason 5 is retired. Fault, cancellation, kill and timeout (6) mark incomplete.
Final totals include the unread pipe suffix at completion. POLL is repeatable.
PULL consumes bytes in order. Writers inherited by descendants cannot extend
the observation past the original process completion.

## Host entry

From the repository root in PowerShell:

```powershell
.\run.ps1 -Program /boot/clitest.xqtb -Arguments @('args', '', 'a b', '你好')
.\run.ps1 -Program /boot/clitest.xqtb -Arguments echo -InputFile .\input.bin
.\run.ps1 -Program /boot/clitest.xqtb -Arguments exit -ExpectedExitCode -17
```

clitest.xqtb is a development fixture; real programs use the same SDK. The entry
builds a fresh explicit-bridge boot image, holds the build lock, and uses a private disk
and headless VM. It does not attach the daily disk.
TimeoutSeconds defaults to 5, range 1..600. InputFile is read as at most 4096 raw
bytes; arguments are checked before building. It is not an interactive stdin pipe.

The printed cli-... directory contains stdout.out/stderr.out as raw byte files,
cli-report.json with actual typed status/counts, and shell-report.json with
source/boot image/mount/VM-cleanup evidence. Exit 0 means a normal, complete program exit
matching ExpectedExitCode. Faults, guest timeouts, unexpected codes,
launch/transport/cleanup failures return 1. A fault's code=0 is not normal success.
Each pull appends raw bytes to both output files. Fault and timeout prefixes survive a failed expectation. Transport timeout is
reported as unconfirmed host failure, not invented guest cancellation.

## Development UART protocol v2

Old SCS1/SCR1 framing and test.ps1 commands retain their original semantics.
v2 requests are SCS2, id:u32, payload_length:u32, payload. Replies are SCR2 with
the old 20-byte envelope (id, RPC status, flags=0, payload_length), then payload.
The reply header status is an operation status, not the child's exit code.

Request payload begins opcode:u32 and a fresh nonzero 64-bit host nonce (two
words). Reply payload echoes that nonce, followed by the operation data:

| Opcode | Request body after nonce | Success body after echoed nonce |
| --- | --- | --- |
| 1 HELLO | empty; id=1, fresh nonce | RunLimits |
| 2 START | timeout, argc, argv_bytes, input_bytes; path[128]; offsets[16]; argv bytes; input bytes | opaque token:u32 |
| 3 POLL | token | RunResult, or S_AGAIN with no data |
| 4 CANCEL | token | empty; completion is polled separately |
| 5 RELEASE | token | cancel if running, then close this observation |
| 6 HEARTBEAT | empty | empty |
| 7 PULL | token | stdout size and stderr size (two u32), then stdout and stderr bytes, 8192 bytes maximum including nonce and counts |
| 8 (retired) | any | S_INVALID |

START obtains its directory grant in the sleeping worker. The launch worker owns temporary handles until transfer, closes them on all outcomes and rejects late work from an expired/replaced session. S_AGAIN means preparation is pending and the host retries with a new request ID. No root selection option remains.

START's fixed body prefix is 208 bytes, path includes a NUL and zero padding,
unused offsets are zero. Body lengths are exact; maximum v2 payload is 7388 bytes
(7400 including envelope). A malformed header too short to contain a nonce may
return S_INVALID with no payload. An incomplete frame idle for 200 guest ticks
is discarded; the host must not reinterpret a late reply as another request.

IDs increase without wrap per session; replay returns S_INVALID. Wrong/inactive
session returns S_DENIED. A fresh HELLO cancels/closes only the previous bridge
owner's runs. Clients match magic, id and nonce before accepting typed results.
Nonce identifies a session, not authentication; this is an explicit development
channel on loopback, not an Internet service or authorization prompt.

The session lease is 200 guest ticks (2 guest seconds). Complete valid control
requests/heartbeats keep it alive. On expiry, only this session's pending tasks
are canceled and all its observations are closed. A dropped TCP connection needs
no guest socket notification: absence of heartbeats triggers cleanup. There is
no reconnect/resume promise; fresh sessions use fresh nonces. Guest scheduling
or synchronous kernel work can delay deadlines; none is a hard wall-clock SLA.
For large outputs, include transport time in TimeoutSeconds. For example, use `-Arguments bulk -TimeoutSeconds 300` with clitest.xqtb to verify 1 MiB stdout and 8 KiB stderr.
The host allows 5 wall-clock seconds per protocol request; this is independent
of the default 5-guest-second program execution deadline. After an incomplete
frame idles beyond two seconds, the old session also expires: recovery needs a
fresh HELLO/nonce, not another heartbeat on the expired session.

Only explicit ShellBridge builds enable UART IRQ4 and allocate an 8192-byte RX
ring plus an 8192-byte frame buffer. The IRQ drains at most 16 bytes without
parsing, allocation or launch. Main-loop RX/TX work is bounded to 128 bytes per
poll; TX uses 16-byte FIFO bursts. Overflow aborts the session rather than execute
an ambiguous frame. Normal builds leave this device path disabled.
The main loop also drains one interrupt-masked RX burst to handle coalesced edges
without giving the single-producer ring a concurrent writer.

Ordinary SCS1 commands execute on a dedicated kernel thread and may sleep for
storage I/O. The worker owns a private command copy and reply buffer until the
main loop publishes the reply. A second ordinary command receives S_AGAIN while
the first is in flight; SCS2 control packets and managed-run maintenance continue
on the main loop. Overflow invalidates the pending reply without reusing the
worker's buffers before it finishes.

## Validation boundary

Native launchers pass an explicit directory grant through the 92-byte ProcessCreateSpec.
See [file-objects.md](file-objects.md).
The core regression covers directory-grant contracts. The host cannot select arbitrary root grants.

regression.ps1 -Suite 'cli,managed-cli' includes real CPL3 CLI tests and a dedicated managed-protocol VM:
exact/max sizes, NUL/UTF-8, short reads and EOF, pointer/role/rights failures,
separate binary stderr, 1 MiB stdout, stalled readers, retained fault output, negative exits, pipe exhaustion,
deadline/cancel, failed descriptors, replay/session isolation, truncated/oversize
frames, and disconnect cleanup while an unrelated user process remains runnable.
The checks use the virtual UART and scoped guest failures.
