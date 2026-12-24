# Bounded host CLI execution

Finite input/capture is a ShellBridge-only internal option of the common process
creation core. Ring3 RUN_START/RESULT/READ/LIMITS and their SDK wrappers are retired;
FEATURE_BOUNDED_RUN is no longer advertised. Ring3 clients use [CreateProcess](process-management.md)
with explicit pipe streams and wait-only completion records.

The private run_capture.h RunSpec is48bytes,version1, with absolute path, packed argv,
optional finite input and timeout. Maximum argv is3072bytes/16arguments; input,
stdout and stderr each4096bytes. Eight capture slots are retained until their
observer closes, including completed captures. Generic creation does not use
this quota. Capture overflow preserves the fitting prefix and terminates with
OUTPUT_LIMIT; deadline uses TIMEOUT. Neither is pipe backpressure.

CliInfo is3168bytes,version2, with opaque role handles,16offsets and3072bytes.
RunResult is88bytes:72-byte version2 ProcessCompletion followed by input_bytes,
out_bytes,err_bytes,incomplete. Completion offset24 is detail (0 none, 1 OOM); offset28 remains zero. Capture results and data remain repeatable after
cleanup. The first terminal event wins; fault/cancel/overflow/timeout mark incomplete.
Host result/read/cancel paths are internal, not Ring3 system calls.

## Host entry

From the repository root in PowerShell:

```powershell
.\run.ps1 -Program /boot/clitest.snx -Arguments @('args', '', 'a b', '你好')
.\run.ps1 -Program /boot/clitest.snx -Arguments echo -InputFile .\input.bin
.\run.ps1 -Program /boot/clitest.snx -Arguments exit -ExpectedExitCode -17
```

clitest.snx is a development fixture; real programs use the same SDK. The entry
builds a fresh explicit-bridge ISO, holds the build lock, and uses a private disk
and headless VM. It does not attach the daily disk.
TimeoutSeconds defaults to 5, range 1..600. InputFile is read as at most 4096 raw
bytes; arguments are checked before building. It is not an interactive stdin pipe.

The printed cli-... directory contains stdout.out/stderr.out as raw byte files,
cli-report.json with actual typed status/counts, and shell-report.json with
source/ISO/mount/VM-cleanup evidence. Exit 0 means a normal, complete program exit
matching ExpectedExitCode; all faults, limits, guest timeouts, unexpected codes,
launch/transport/cleanup failures return 1. A fault's code=0 is not normal success.
Fault/limit output is saved before the expectation fails. Transport timeout is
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
| 7 READ | token, role, offset, capacity<=4096 | raw captured bytes; status=byte count |
| 8 START_ROOT (10.1 only) | root_rights:u32, followed by the START body | opaque token:u32; S_AGAIN while the root is being prepared |

START_ROOT accepts nonzero rights within FS_WORKSPACE_RIGHTS (no EXECUTE).
Its extra 4 bytes count against the same 7388-byte payload maximum. Ordinary
reads use READ|LOOKUP|ENUM|DELEGATE; explicit readonly-mutation tests may request
the other workspace bits. The capture caller also explicitly supplies the legacy /boot execution/delegation
directory through the existing pending_boot mechanism, so ext2qa can create a
restricted child. Ordinary START receives no such grant. No Ring 3 syscall or
ambient authority is added.
A dedicated sleeping kernel worker opens the already mounted new root, using a
private handle table until it can transfer ownership to the current session.
A replaced/expired session receives no late result. S_AGAIN means no process
was started; the host retries with a new request ID. Other errors are not retried.
Fresh HELLO/expiry also closes the cached directory handles. The old START
operation and its maximum argument/input capacities are unchanged. Remove op8,
the worker and ext2qa when the 10.2 workspace migration replaces this fixture.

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

Native launchers pass an explicit directory grant through the 72-byte ProcessCreateSpec.
See [file-objects.md](file-objects.md).
The core regression covers directory-grant contracts. Host run.ps1 does not supply grants.

regression.ps1 -Suite 'cli,managed-cli' includes real CPL3 CLI tests and a dedicated managed-protocol VM:
exact/max sizes, NUL/UTF-8, short reads and EOF, pointer/role/rights failures,
separate stderr, output limits, retained fault output, negative exits, quotas,
deadline/cancel, failed descriptors, replay/session isolation, truncated/oversize
frames, and disconnect cleanup while an unrelated user process remains runnable.
The checks use the virtual UART and scoped guest failures.

根目录工作线程只在 START_ROOT 首次需要对应授权时创建，任务完成即退出；创建失败原样返回错误，不占用开机线程基线。未发布句柄取消仅退回仍为该槽最新值的 cookie，已发布身份不回收。
