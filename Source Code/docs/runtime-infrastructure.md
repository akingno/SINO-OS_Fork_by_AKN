# Kernel diagnostics

## Incident records

Only three severities are defined. A warning indicates continued operation with degraded service, an error indicates a failed operation or task, and a panic indicates a kernel halt. There is no message or information level. Examples of the first line are

```text
[WARNING] ps2 ack-unavailable command=0x000000F4 phase=ps2.init
[ERROR] task user-fault pid=0x00000081 phase=runtime
[PANIC] cpu exception vector=0x00000008 phase=runtime
```

Use `KLOG_WARNING`, `KLOG_ERROR` or `KLOG_PANIC` with short literal module, event and field names and an observed u32 value. The event may contain spaces. Keep records below 128 bytes including the newline. One ring insertion holds the header. The following raw crash detail retains its original layout. A software panic reports the return address of its caller, not a saved CPU exception PC.

The default build keeps incidents. `powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -DebugLog` adds the current initialization phase to the header. `KLOG_PHASE` takes a static literal, emits no text and does not evaluate its argument when disabled. The phase describes global boot progress, not the current thread or the cause of a crash. Both prepare.json and build.json record debugLog. Physical serial capture is not implemented here.

### Reading the evidence

Keep the original bytes, identify the build, find the first failure and inspect the associated registers and trace. A level describes the effect, not the root cause. Preserve records before and after it. Do not infer a fault from an incomplete line or a silent CPU. Userspace can also write raw bytes, so text prefixes are not authenticated. The 16 KiB ring can wrap and does not survive reboot. Use host capture for postmortem analysis.

| Producer | Consumer and compatibility |
| --- | --- |
| kernel.cpp, console_host.cpp | dev-run.js and test-boot.js use Build ID and ready markers |
| scheduler.cpp, crash.h | decode-crash.js requires the original USER crash line, registers and trace |
| panic.cpp, task/process.cpp | test-kernel-stack.js checks the double fault context, trace and halt |
| disk.cpp, fs/ext2/startup.cpp | disk wait and ext2 tests match the channel-stop text and root status |
| SYS_LOG, probes, self-checks | test-dmesg.js and the bridge use raw byte counts, exact markers and ring wrap |

## Legacy byte stream

`src32/klog.h` declares `pr_debug`, `pr_debug_hex` and length-delimited `klog_write_bytes`. Output is always enabled, including early boot/panic, through QEMU debug port 0xE9. No prefix/newline is added. Hex output remains `0x` plus eight uppercase digits. Ring 3 uses `Log` / `SYS_LOG` and never writes the I/O port directly.

The retired GUI language table and its generator have been removed. `SYS_UI_LANGUAGE` retains its number and returns `S_INVALID` under both execution policies. Builds no longer require Python.

`tests/host/test-src32-refactor.js --group diagnostics` has four checks for logging and unchanged source inputs. See [testing.md](testing.md).

Only ShellBridge builds provide a READY rendezvous for trusted disk/job/liveness/cleanup probes. Program identity and launch mode select the exact marker. SYS_LOG parks that probe after recording READY; the host arms the disk delay and sends `probe-continue`. The wait is bounded and cancellation unwinds it. This is test instrumentation, not a user ABI or part of ordinary images.
