# Interactive sessions and process creation

The console host creates strict Shell and command processes through `CreateProcess`; see [the process contract](process-management.md). The kernel stores typed intent, while conhost selects the executable and attenuates grants. IX_START=12 is retired and returns S_INVALID.

`InteractiveSpec` is 3164 bytes, version=1: size/version/program/id/argc/bytes/rights, 16 offsets, and 3072 argument bytes. Only the foreground root primary client may IX_SUBMIT. The kernel allocates exactly the header plus actual argument bytes, validates the packed strings and owns this copy until completion, cancellation, startup failure or control close. No large request lives on a kernel stack.

`IX_REQUEST=13` returns only the 20-byte version=1 InteractiveRequestInfo (size/version/program/id/rights). conhost calls CreateProcess with control and request_id and zero argv fields. The kernel uses its saved arguments and Shell parent identity. A wrong ID returns S_NOTFOUND; a consumed/running ID returns S_BUSY. An accepted request that fails validation or allocation publishes a negative startup result and frees its payload. Unrecognized requests can be corrected before acceptance.

`IX_RESULT=15` returns InteractiveResult: 16-byte header plus 72-byte ProcessCompletion, total88, version=1. Startup failure has negative status; normal completion has status=0. Bit31 of extra selects blocking, low bits contain0..60000 tick timeout (zero indefinite). Expiry leaves result pending; consumption is once. `IX_FINISH=16` uses the owned leader observer and waits for every job member to finish cleanup, restores the existing Shell client, then publishes the saved leader result. Cross-session observers cannot finish a command.

Root creation uses request_id=0. Terminal client and three stream roles, directory grants and CliInfo exist before PID publication. Failure rolls back resources and foreground state. Ordinary children consume no finite capture slots or capture pages. The current protocol admits one foreground command intent per root; this is not background job control.

Terminal metadata is allocated by size from the kernel heap. Input/output are separate4096-byte pages; line/editor buffers remain at their existing sizes until10.2. Requests are separate heap allocations. Read/write and readiness use the same4096 capacity and preserve backpressure. Stream roles cannot change mode or submit requests.

Ctrl+C is delivered as TERM_KEY/value3. With TERM_PROCESSED it cancels the foreground group; otherwise it is a key event. Shell editing uses raw mode, and each command is a separate group. Closing the final control or hanging up terminates all session members. Leader exit alone does not release the foreground; job completion waits for every descendant. See [job control](job-control.md).


Verify with interactive, shell-waits, normal console and test-process.js management/create according to tests/TESTING.md.
