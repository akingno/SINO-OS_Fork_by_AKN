# Shell commands

Run `help` to list commands by category. Use `help NAME` for the syntax and options of a command or alias, such as `help grep`, `help dir`, `help edit` or `help colors`.

The production image contains conhost, pvsh, gcmd and edit. `user/commands/shell_commands.h` is the shared help, alias and completion catalog. All command workers are strict caps=0 processes with explicitly attenuated directory grants; gcmd handles the retained external commands.

| Commands | Behavior |
| --- | --- |
| `edit [+line] [--] FILE` | Open one file in the foreground. Ctrl+G shows help, Ctrl+S saves and Ctrl+X exits. See the [editor guide](editor.md). |
| `colors [init\|reload\|reset]` | Show the current palette and samples. Run `colors init` once, then `edit ~/config/colors.conf`. Change an existing setting, save and exit. Run `colors reload`. Successful reload and session-only reset clear the screen. Only the no-argument form supports output redirection or a foreground pipeline. See [configuration](config-files.md). |
| cat, grep, wc | Read inputs in order. cat copies bytes, grep selects lines by literal substring and wc prints newline, word and byte counts per input. cat and grep replace control bytes on terminal output only, preserving tab and newline. |
| head, tail | Print the first or last N lines of one file or stdin. N defaults to 10. |
| tee | Copy stdin to stdout and one file. Use -a to append. |
| uniq, sort | Group adjacent lines or sort all lines by unsigned byte value. |
| stat | Report file or directory metadata, one record per successful path. |
| find | Walk one tree in directory order with name, type and depth filters. |
| ls | List entries and resolve paths under one root including /boot, /apps and /home. ls preserves directory `/` suffixes, escapes names and continues after an entry metadata error. |
| echo | Text output, -n/-e, in-place truncation for > and append for >>. |
| touch, mkdir, rmdir, rm | Process paths in order. mkdir -p creates missing parents. rm removes files, rm -r descends and rmdir removes empty directories. |
| cp | Stage each file before publication, including /boot sources for ordinary cp. Same-file copies are rejected. |
| mv | Rename within the same mount; existing targets are not overwritten. |
| pavofetch | Display system information and a 16-color terminal palette. |
| uptime | Show elapsed kernel timer time in days and HH:MM:SS. |
| free | Show total, used and free managed memory in KiB. |
| date | By default print the RTC calendar as `YYYY-MM-DD HH:MM:SS`. |
| ps | Show processes in the session. |
| dmesg | Show the last 20 log lines or specify a positive count. See [crash reports](crash-reports.md). |
| calc | Evaluate a quoted expression with 15 significant digits. See [floating-point SDK and examples](floating-point.md). |
| kill PID | Request cancellation of one process. See [job control](user-shell.md#job-control). |
| jobs, fg, bg | List, foreground or resume a whole [pipeline](user-shell.md#pipelines). |
| help, pwd, history, env, status, jobs, colors (no arguments) | Display builtins support [foreground output redirection](user-shell.md#single-command-redirection). |
| cd, export, unset, clear, exit | Change Shell state. cd defaults to /home/user (~). / is the namespace root. Exiting restarts the console Shell. |

Default [aliases](config-files.md) are DIR/dir/LS→ls, TYPE/type/CAT→cat, cls→clear, md→mkdir, del→rm, copy→cp and ren→mv. Interactive pvsh resolves aliases before launch. gcmd receives the resolved command and arguments. Removed tools and diagnostic commands are absent from help, completion, routing and product packaging. Tests use their own probes and private host control channel.

Successful mutations commit before returning success. A failed commit reports unconfirmed persistence. Read-only fallback reports its mode and rejects writes. Names, offsets and file data use the [VFS contract](vfs-core.md); the terminal display remains ASCII. See [workspace semantics](workspace-shell.md) and [C evidence](ext2-c-implementation.md).

## System overview

Run `pavofetch` without arguments. A standalone foreground invocation clears the local terminal before drawing. Pipelines, background jobs and redirected stdout preserve the display. The local color console shows the
PavoShell eye alongside system information at widths of 56 columns or more.
Narrow displays stack the eye above the fields where space permits.
The swatches use VGA order (0–7, then 8–15). Long values end in dots.

`pavofetch | cat`, `pavofetch >info.txt` and remote commands emit plain
text without artwork or color escapes. OS identifies the build and target
architecture. Shell appears when launched by PavoShell. CPU uses the CPUID
brand when available, falling back to vendor and architecture. Terminal
reports session columns and rows. Memory shows used and total managed KiB
from the same snapshot as Uptime. Separate runs can observe different usage.

## Recursive commands

- `ls -R` lists each directory on entry. Hidden names and sorting are controlled per directory. Subtree order follows directory enumeration.
- `grep -r [-ivnc] TEXT [PATH ...]` defaults to the working directory, uses literal matching and prefixes hits with the file path. Line numbers restart per file. Counts replace matched lines. Exit codes are 0 for a match, 1 for none and 2 for an input error.
- `du [-b] [--] [PATH ...]` reports allocated bytes, or logical bytes with -b. It counts the directory itself and each hard-link name, prints children before totals and suppresses incomplete totals on an error or u64 overflow.
- `cp -r [--] SOURCE TARGET` creates a missing target or merges under TARGET/basename(SOURCE) for an existing directory. Overlapping directories and same-file copies fail. Each file becomes visible at Stage publication. There is no tree rollback.
- `rm -r [--] PATH ...` refuses the mount and home roots, the current directory and its ancestors, and final dot components. Successful child deletion restarts the parent scan at zero. On stable trees each restart has one fewer entry.

Both recursive writes stay on the data mount. The [volume condition](vfs-core.md) aborts on concurrent writes, including unrelated ones. Failure or cancellation can leave earlier work visible. The Shell commits the volume at group completion. A stopped job can still have its changes committed by another session. Retry an uncertain commit separately, never replay a removal automatically.

## Everyday commands

- `date +FORMAT` supports %Y %m %d %H %M %S and %%. `cal [MONTH YEAR]` uses Gregorian dates in 1900..9999 with Sunday first. `sleep SECONDS` converts whole seconds to a checked u32 tick count and waits in chunks of at most 1000 ticks.
- `seq [FIRST [STEP]] LAST` accepts signed 32-bit integers. FIRST and STEP default to 1. Zero steps are invalid. `basename PATH` and `dirname PATH` operate on text, discard trailing slashes and preserve the root. For empty input they print an empty line and a dot respectively.
- `which NAME` checks active aliases, builtins, command workers and PATH. It tries the exact name before adding .xqtb to extensionless names. It checks the resolved system mount without running or validating the image.
- Literal `time` at the start of a foreground pipeline reports real elapsed seconds to Shell stderr, including launch and foreground wait through completion or the first stop. A later fg starts a separate wait. The measured status is preserved. Pipe data and command redirections exclude the timing line.

## Uptime and memory

```sh
uptime
free >memory.txt
free | wc -w
```

Both commands take no arguments and make one read-only
[system snapshot](os-interface.md) query each. They support pipes and
redirection. An extra argument returns 2. If the query fails or the
record is invalid, the command reports the error on stderr and returns 1.

`uptime` prints a line such as `up 2d 03:04:05`. The value counts timer
interrupts from the start of kernel PIT service, divided by the reported
frequency and rounded down to whole seconds. It is independent of the RTC
and continues across a 32-bit tick rollover.

`free` prints one line in the form `KiB total=1200 used=800 free=400`.
These example numbers correspond to 300 managed pages of 4 KiB each,
100 of them free. The kernel reports low and high pools separately.
The command sums their published pages to obtain total memory, sums their
free pages, then subtracts free from total. Reserved or inaccessible memory
is excluded. Cached pages count as used until released. Total can be
smaller than the RAM configured for the VM.

## Reading the calendar

```sh
date
date >stamp
date | wc -c
```

`date` without arguments reads one complete calendar sample, uses a
24-hour clock and writes exactly 20 bytes including the final LF. It does
not set the clock, convert time zones or label the time as UTC. An
unavailable, stale or invalid sample produces a diagnostic on stderr and
status 1 with no timestamp. Unsupported formats or extra arguments produce usage status 2.

The SDK's `Calendar` calls `SYS_CALENDAR` once. On success the 32-byte
version 1 record contains eight u32 fields in order, size, version, year,
month, day, hour, minute and second. The RTC driver validates the calendar
before caching it. It returns S_AGAIN if no valid sample exists or the
last good sample is more than 200 ticks old.

## Creating and removing paths

```sh
mkdir -p reports/daily reports/weekly
touch reports/daily/notes reports/weekly/notes
rm reports/daily/notes reports/weekly/notes
rmdir reports/daily reports/weekly reports
```

Each command accepts one or more paths. Use `--` before a leading dash
as in `touch -- -draft`. Options end at the first path. A missing operand
or unknown option returns 2 before any paths are changed.

- `mkdir [-p] [--] path [path ...]` normally requires an existing parent
  and a new directory name. With `-p`, existing directories are accepted
  and missing ones are created in traversal order. Type `mkdir -` or
  `md -` and press Tab to complete `-p`.
- `touch [--] path [path ...]` creates missing files and preserves existing
  file contents.
- `rm [--] path [path ...]` removes files. Only explicit -r enables recursion.
- `rmdir [--] path [path ...]` removes empty directories. List children
  before their parents.

Every path is resolved under the Shell's grant. The worker uses the current
directory supplied by pvsh even if PWD was changed in the environment.
For example, `mkdir -p a/../b` creates a before visiting its parent. If a
is a regular file, traversal fails at a and cannot create b through it.

On an operand error the command reports that path on stderr, continues
with the next path and returns 1. Successful changes, including intermediate
directories, remain in place. The Shell attempts to commit them even on
failure. A separate save error means durability was not confirmed.
For example, when work/file is a regular file, `mkdir -p work/a work/file/b work/c`
creates both work/a and work/c and reports only work/file/b.

## Finding paths

`find [path] [-type f|d] [-name pattern] [-maxdepth N]` visits the starting
path (default `.`) at depth zero. Use `--` before a path beginning with a dash.
Tests are combined. Filtering a directory never hides its descendants.
`-maxdepth 0` inspects only the start. A quoted pattern matches a single
basename including hidden names. Example commands follow.

    find logs -name '*.txt' -type f
    find . -maxdepth 1 -type d
    find /home/user -type f | wc -l

Output follows the directory's own order, depth first. Each match contributes
a path and newline to stdout. A successful empty selection returns zero.
A read error goes to stderr and makes the result incomplete. Traversal can
cross mounts within the granted root. See [directory traversal](fs-client.md).

## Listing directories

```sh
ls -la
ls -lhS reports
ls -Sr reports | head -n 5
ls -l -- -archive
```

`ls [-alhSrR] [--] [path ...]` defaults to the current directory. Files are printed by name and directories are listed in operand order. Combine
flags or pass them separately. Use `-a` to include hidden names and `-l`
to print kind and logical byte length. Directory names end in a slash.
Names escape backslashes and bytes outside printable ASCII as `\xNN`.

With `-l`, `-h` displays bytes below 1024 as integers with B, then uses
KiB through EiB rounded to one decimal place. Rounding up to 1024.0
promotes the value to the next unit. For example, 1024 and 1025 bytes
both display as 1.0KiB.

`-S` puts larger entries first using the original length. Equal lengths
use ascending unsigned name bytes before escaping. Add `-r` to reverse
both comparisons. Missing metadata always sorts last. The command reports
the affected names on stderr, lists the remaining entries and returns 1.
In long format an unavailable size appears as `? error -N`.
Using `-h` without `-l` or `-r` without `-S` returns usage status 2.

Without `-S`, ls streams entries in directory order. Sorting has a 1 MiB
budget for entries and copied names. If they do not fit, ls returns 1
without printing a partial listing. Omit `-S` to list a larger directory.

## Filter inputs

Use `cat [-n] [--] [file ...]`, `grep [-rivnc] [--] text [file ...]` or
`wc [-lwc] [--] [file ...]`. Short options can be combined or repeated.
With no file operands the command reads stdin. Each standalone `-` reads
from the current position of that same stream. For example, `cat a - b <c`
copies a, c and b. Use `./-` for a file named `-` and `--` before an initial
option-like filename or grep pattern. Only paths require a directory grant.

Each file is closed before the next is opened. Input errors identify the
command and path on stderr and processing continues with the next operand.
Output errors stop processing. Usage errors return 2.

- `cat -n` prefixes each line with a decimal number starting at 1 and a tab.
  Inputs concatenate without an extra LF. If a file ends mid-line, the next
  file continues that line without a second number.
- `grep` matches literal bytes within a line. An empty pattern matches every
  line. `-i` folds ASCII letters only, `-v` inverts selection and `-n` prints
  the original one-based line number per input. `-c` prints selected line
  counts instead of numbered lines. Multiple inputs use colon-separated
  source prefixes and terminate each selected record with LF. A single input
  preserves an unterminated last line. Exit status is 0 for any selected line,
  1 for none and 2 for any error, including a failed final output flush.
- `wc` prints the selected columns in newline (`-l`), word (`-w`), byte (`-c`)
  order regardless of option order. All three are enabled by default. Only
  LF counts as a newline. With several inputs each successful count has a
  source label, followed by a total over the successful inputs.

Source labels use the Shell's grant-rooted paths and `-` for stdin.
cat and wc return 1 on input or output errors. Check grep's own status
directly with `grep -ic warn log; echo $?`. In a pipeline the Shell reports
the last stage's status.

## First and last lines

```sh
cat large | head -n 1 >first
tail -n 20 build.log
grep warn build.log | tail
```

Both commands accept `[-n N] [--] [file]`. N is an unsigned decimal count
from 0 through 4294967295. Zero checks any named file without consuming
stdin. Omit the file or use `-` for stdin. LF terminates a line. A nonempty
unterminated suffix counts as a line and keeps its original bytes. A final
LF adds no empty line. Display filtering follows cat.

head stops at the requested LF without waiting for EOF. A block read may
consume bytes beyond that LF. tail searches a named file backwards in
64 KiB blocks and copies the selected range up to the initial file length.
An unexpected EOF in that range reports a changed file.

For pipes and redirected stdin, tail reads forward into a queue that grows
as needed. The 4 MiB budget includes queue links, indices and partially
occupied blocks. Exceeding the budget fails without printing a partial
suffix. Prefer `tail -n N file` over `tail -n N <file` for very long lines.
Neither command follows later appends.

## Grouping and sorting

```sh
uniq -c names
sort names | uniq -c >counts
sort -r <names | head -n 5
```

Both commands accept one file. Omit it or use `-` for stdin. Only LF ends
a line. CR, NUL and high bytes participate in comparisons. Pipes and files
preserve these bytes even when the console cannot display them.

`uniq [-c] [--] [file]` writes the first line of each adjacent group,
including its original line ending. For input `b, a, b` on separate lines,
all three groups survive. Sort first to collect both occurrences of b.
With `-c`, each group starts with its decimal count and one space. The
current representative and incoming line each have a 4 MiB limit including
any LF. Earlier groups may already have been written when a later line fails.

`sort [-r] [--] [file]` compares bytes lexicographically, placing a shorter
prefix first. Reverse order keeps equal lines in input order. Each output
line ends in one LF even if the last input line had none. The 8 MiB working
budget includes the input, a possible final LF, two 8-byte index entries
per line and both I/O buffers. A file with many short lines can exceed this
budget even when its contents fit. Sorting uses no temporary files. A read
or budget failure leaves stdout empty. Both commands return 1 for I/O or
budget failures and 2 for invalid arguments.

## File and directory metadata

```sh
stat notes.txt /home/user /boot/readme.txt
stat -- -draft ./-
stat logs missing notes.txt >metadata 2>errors
```

`stat [--] path [path ...]` opens each path for reading and queries
`FileStatV2` on that handle. It neither reads the file contents nor lists
directory entries. The Shell grants only read and lookup rights. A missing
operand or standalone `-` is a usage error (2). Use `./-` for that filename.
An inaccessible path produces a diagnostic on stderr. Remaining paths are
still processed and the command returns 1. Success returns 0.

Each line starts with the grant-rooted path and reports these fields in order.

| Field | Meaning |
| --- | --- |
| type | `file` or `directory` |
| length | Logical length in bytes, including holes in a sparse file |
| allocated_bytes | Storage reported by the backend, independent of logical length |
| mount_id, object_key | Together identify the object on its mount. Appending keeps the identity. Staged replacement can change it. |
| change | VFS change token for the live node. It is not a timestamp or a persistent version across remounts. |
| readonly | 1 for a read-only mount, 0 otherwise. This does not describe the caller's write rights. |

Directory sizes describe the directory itself. The command does not sum
descendant sizes or infer permissions and timestamps. Use `status` to inspect
the previous command's exit information.

## Copying a stream to a file

```sh
grep warn log | tee warnings | wc -l
tee -a history <today
cat finite | tee saved | head -n 1
```

`tee [-a] [--] file` takes one target. Use `./-` for a file named `-`.
It copies bytes unchanged, including NUL and an unterminated final line.
The worker rejects a target that shares a file with stdin or stdout. It
also rejects file-backed stdin and stdout pointing to the same object.
Shell redirects have already opened their files at this point, so avoid
`tee out >out` as the redirect can truncate out before tee starts.

By default tee stages a replacement and publishes it only after EOF and
successful file writes. A concurrent change to the observed destination
prevents replacement. Cancellation before publication discards the stage.
With `-a`, each write appends at the current end of the file. A failure or
cancellation can leave a prefix. The worker commits the published stage or
the workspace containing the append. A commit error means the visible
change has no durability confirmation.

If the target fails to open or write, tee continues forwarding to stdout.
If stdout closes, tee continues saving while the file is usable. Use a
finite source with head. Each output retries only its own unwritten suffix.
When both outputs fail, reading stops. Invalid syntax returns 2. Input,
output, publication and commit failures return 1. A pipeline reports its
last stage's status, so a successful head or wc cannot confirm a save.

## File output

Except for tee, which writes each block directly to both sinks, gcmd batches file stdout in a separate 64 KiB buffer. The [SDK output buffer](terminal-sdk.md) flushes before waiting for more input. Terminal and pipe output bypass the
buffer. Before reporting a diagnostic or returning, gcmd flushes pending
bytes and retains the first error. A failed flush makes a successful
command fail. The SDK retries only the remaining suffix of a short write.

The ShellBridge redirect test compares direct and buffered output to a
private ext2 volume. These are single QEMU samples with one virtual CPU
from build `regression-20261228-152426-05bec25b`. Calls count submissions
to StreamWriteAll, including any confirmed short writes within one call.
Elapsed time comes from the process completion record and excludes the
Shell's later directory commit. These figures are observations only.

| Command | Output checked | Direct calls / ms | Buffered calls / ms |
| --- | --- | ---: | ---: |
| ps | PID and PPID header | 45 / 240 | 1 / 40 |
| wc rows | `32 32 64` plus newline | 6 / 50 | 1 / 30 |
| grep x rows | 32 lines of x | 32 / 170 | 1 / 20 |
| cat rows | same 64 input bytes | 1 / 40 | 1 / 40 |

The specialty saves `redirect-measurements.csv` in the build directory.
