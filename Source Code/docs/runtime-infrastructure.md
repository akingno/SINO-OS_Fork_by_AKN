# Kernel diagnostics

`src32/klog.h` declares `pr_debug`, `pr_debug_hex` and length-delimited `klog_write_bytes`. Output is always enabled, including early boot/panic, through QEMU debug port 0xE9. No prefix/newline is added. Hex output remains `0x` plus eight uppercase digits. Ring 3 uses `Log` / `SYS_LOG` and never writes the I/O port directly.

The retired GUI language table and its generator have been removed. `SYS_UI_LANGUAGE` retains its number and returns `S_INVALID` under both execution policies. Builds no longer require Python.

`tests/host/test-src32-refactor.js --group diagnostics` has four checks for logging and unchanged source inputs. See [testing.md](testing.md).

Only ShellBridge builds provide a READY rendezvous for trusted disk/job/liveness/cleanup probes. Program identity and launch mode select the exact marker. SYS_LOG parks that probe after recording READY; the host arms the disk delay and sends `probe-continue`. The wait is bounded and cancellation unwinds it. This is test instrumentation, not a user ABI or part of ordinary images.
