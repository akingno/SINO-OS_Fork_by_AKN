> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# User Shell

At boot, the [text console](text-console.md) starts strict `/boot/pvsh.xqtb`
through [root creation](interactive-runs.md). The Shell opens a
[writable workspace](workspace-shell.md).

## Authority and paths

The console host uses compatibility policy with caps=0 and holds a kernel-issued
single root grant. The Shell and external tools run with PROCESS_STRICT and caps=0.
The system root contains /boot, /apps and the /home mount point. The Shell starts
in /home/user and abbreviates this directory as ~ in the prompt. pwd prints the
absolute path. Threads share cwd. Children can change their snapshot independently.
The system volume is read-only. The data volume does not allow program execution.

`cd` resolves raw `.`, repeated separators and `..`; traversal above the grant
root is rejected. Absolute paths restart at the grant root. Paths including NUL
fit 4096 bytes. Failed Chdir preserves the old cwd. Active cwd and ancestor directories are protected against deletion and moves.

pvsh selects `gcmd.xqtb` for the tools in [shell-tools.md](shell-tools.md).
The tool name remains argv[0]. Each worker gets only its required directory rights.
External programs inherit the root and cwd through INHERIT_FS.
In a test image, `/boot/hello-fixture.xqtb one two` gets three arguments including the
original program name. Builtins and gcmd tools have priority. A bare filename
is looked up in each colon-separated PATH directory, first exactly and then
with .xqtb appended when the command contains no dot. Empty entries are skipped. Explicit paths bypass PATH.
Missing programs give 127. Denied execution and load failures give 126.
The initial HOME is /home/user and PATH defaults to /boot:/apps. PWD tracks the
logical absolute cwd returned by GetCwd. Changing these strings grants no rights.

## Commands and syntax

| Command | Behavior |
| --- | --- |
| `aliases` | List active [command aliases](config-files.md). Use `aliases init`, edit `~/config/aliases.conf`, then `aliases reload`. `aliases reset` restores defaults for this session. |
| `colors` | Show the [Shell palette](config-files.md). Use `colors init`, `colors reload` or `colors reset` to manage it. |
| `help [name]` | List commands or show usage and options for a command or alias. See `help edit` for the [editor](editor.md). |
| `export NAME=value` | Set a variable for this Shell and future children |
| `unset NAME` | Remove a variable |
| `env` | Print the current exported environment |
| `pwd` | Print logical cwd |
| `cd [path]` | Change cwd; omitted path or ~ selects /home/user, - selects the previous cwd |
| `clear` | Clear the console scrollback and redraw the prompt |
| `pavoshell` | Clear the display and show the welcome screen again in the current interactive Shell |
| `history` | Print the last 64 recorded lines, including itself |
| `status` | Print retained signed code, completion reason and startup status |
| `jobs` | List active jobs by slot, state and original command |
| `kill PID` | Request cancellation of one process by its decimal PID from `ps` |
| `fg [id]`, `bg [id]` | Bring a job to the foreground or resume it in the background |
| `exit [0..255]` | Exit with explicit or retained code. Repeat to confirm while jobs exist. After a failed save, consecutive exit retries the save and warns before leaving if it fails again. Job cleanup must still succeed. |
| `echo [args...]` | External tool prints arguments separated by spaces |
| `pavofetch` | [Show CPU, OS, Shell, uptime, managed memory, terminal size and a local 16-color palette](shell-tools.md#system-overview) |
| `uptime`, `free` | [Show elapsed kernel time or managed memory in KiB](shell-tools.md#uptime-and-memory) |
| date [+FORMAT], cal, sleep, seq, basename, dirname, which, time | [Everyday commands](shell-tools.md#everyday-commands) |
| du, cp -r, rm -r, ls -R, grep -r | [Recursive commands](shell-tools.md#recursive-commands) |
| `date` | [Print one RTC calendar sample](shell-tools.md#reading-the-calendar) |
| `mkdir [-p] [--] path [path ...]` | [Create directories and optionally their parents](shell-tools.md#creating-and-removing-paths) |
| `touch`, `rm`, `rmdir` followed by `[--] path [path ...]` | Process files or empty directories in order and continue after errors |
| `find [path] [-type f or d] [-name pattern] [-maxdepth N]` | [Walk a tree](shell-tools.md#finding-paths) |
| `ls [-alhSrR] [--] [path ...]` | [List files or directories, optionally sorted by size](shell-tools.md#listing-directories) |
| `cat [-n] [--] [file ...]` | Copy inputs in order, optionally numbering lines continuously |
| `grep [-rivnc] [--] text [file ...]` | Select literal matches. Status 0 for selected lines, 1 for none, 2 for errors |
| `wc [-lwc] [--] [file ...]` | Select newline, word and byte counts. Multiple inputs include a total |
| `head [-n N] [--] [file]`, `tail [-n N] [--] [file]` | Read the first or last N lines, default 10 |
| `tee [-a] [--] file` | [Copy stdin to stdout and one file](shell-tools.md#copying-a-stream-to-a-file) |
| `uniq [-c] [--] [file]`, `sort [-r] [--] [file]` | [Group adjacent lines or sort by byte value](shell-tools.md#grouping-and-sorting) |
| `stat [--] path [path ...]` | Show [file and directory metadata](shell-tools.md#file-and-directory-metadata) |

Input lines contain at most 1023 bytes. Expanded arguments and environment
share the [128 KiB startup budget](process-management.md).
Single/double quotes preserve spaces and empty arguments; adjacent quoted and
unquoted fragments concatenate. Backslash escapes the next byte except inside
single quotes. UTF-8 argument bytes are preserved. Unterminated quotes, trailing
escapes, embedded NUL and unsupported control bytes are syntax errors.
Expand $NAME or ${NAME} outside single quotes, including inside double quotes.
Use ASCII letters or underscore for the first character and allow digits thereafter.
An escaped dollar sign is literal. Missing variables expand to empty strings.
Values are never split into words or parsed as shell operators.
ASCII `$?` expands to the previous status, captured once for all stages.
The parser checks the entire line before expansion or launch. Tab completes
commands after connectors and filenames after redirects, including partially
quoted names. Up recalls the whole submitted line. Enter expands it again
using the current environment and status.
For example, `args "" "a b"` passes two arguments after
the command name, one empty and one containing a space.

## Filename expansion

Only direct, unquoted and unescaped `*` and `?` in argument words or
redirect targets are active. A star matches zero or more characters and a
question mark matches one UTF-8 scalar (one byte for an invalid sequence).
Neither crosses a slash. A leading dot must be written explicitly.
Command names, alias prefixes and variable values remain literal. For example,
`echo "$dir"/*.txt` uses the value of dir as data. `*.xqtb arg` tries the
literal command name. Use `find logs -name '*.txt'` to pass a pattern to find.

Each word produces matches in unsigned byte order. Spaces, pipes and semicolons
inside names stay in one argument. A pattern with no matches stays literal in
argv. An unreadable search directory is an error. Redirects require exactly
one match. For instance, `echo x >first >*.txt` leaves first untouched if
the last pattern is ambiguous. An executed pipeline freezes all expansions
before opening its first file. A skipped branch does no directory reads.
A later open or launch failure can still leave earlier redirections in place.

For path commands such as `rm` and `mkdir`, pvsh encodes generated names
beginning with a dash as relative paths (`./-r`, `./--`). This protects the
shared option parser even through aliases. External commands receive the
original matches and are responsible for parsing their own options.
Use `--` or `./` explicitly when writing potentially ambiguous literal names.

## Command lists

Use `;` for unconditional sequencing, `&&` to continue on success and
`||` to continue on failure. Pipelines bind first. The two conditional
operators have equal precedence and associate left to right. A single
trailing semicolon is allowed. Background execution with `&` still requires
an independent pipeline.

    mkdir work && cd work
    export MSG=hello; echo "$MSG"
    cat <in | grep key >matches && cat matches
    missing_cmd; status && echo $?

Syntax errors anywhere in the line prevent all execution. A skipped pipeline
does no expansion, program lookup, job reservation or redirection. A selected
pipeline sees cwd, PATH and variables as updated by earlier commands. Its
condition uses the last stage after group cleanup and the applicable commit.
For example, `echo ok || echo skip && echo next` prints ok and next.

`$?` starts at zero and preserves signed exit codes. A successful `status`
display satisfies `&&` while retaining the result it printed. The final
example above prints 127 after displaying the lookup error. Blank input
and background notices leave the retained result unchanged.

Ctrl+C cancels the remaining line even if the pipeline leader already exited.
Ctrl+Z stops the job and ends the line. Resuming the job does not resume
the list. Normal exits with code 130 or 148 still participate in conditions.
An exit confirmation warning also ends the line. `clear` (also `cls`) and
`pavoshell` wait for the frontend to acknowledge the clear before sending
more output. The input loop draws one prompt after the command list finishes.
Ctrl+L clears scrollback and redraws the unfinished line at its current cursor.

`pavoshell` takes no arguments. It shows the same heading, terminal dimensions,
workspace mode and help hint as startup. The lettering appears when it fits.
Only startup preserves the preceding disk notices. Redisplay keeps the current
directory, environment, palette, command history and jobs. For example,
`cd /boot; pavoshell; pwd` prints /boot before the final prompt.
Pipelines, redirection, background execution and remote one-shot commands
cannot invoke this interactive builtin.

## Single-command redirection

External programs and gcmd accept `<` or `0<` for input, `>` or `1>` for
stdout, and `2>` for stderr. Double the output operator to append. Only an
unquoted, adjacent numeric word selects a role. Targets may precede the
command or appear between arguments. They are removed from argv.

In a single foreground stage, bare `colors`, `pwd`, `help`, `history`, `env`, `status` and
`jobs` accept output redirects and `2>&1`. Input redirects are rejected
before opening any target. Other Shell builtins reject all redirects.
An unredirected display builtin can start a foreground pipeline, for example
`history | grep ls`. The Shell writes to the parked reader without blocking.
If the output exceeds pipe capacity the Shell rolls back the job. The last
stage sets the result. Other builtin positions and background builtins are rejected.

| Role | Display builtin behavior |
| --- | --- |
| stdout | Command data, including the explicit listing from `jobs` |
| stderr | Usage errors and command diagnostics |
| Shell terminal | Prompt, editing, binding errors and asynchronous job notifications |

Each call flushes its own output and releases temporary handles before
committing changes. A write or commit failure makes the command fail.
Successful `status >saved` preserves the status it printed and satisfies
`&&`. In `pwd >here; cat here`, only cat prints the path on the terminal.

Bindings change left to right. With `cat missing >all 2>&1`, both outputs
share the file position. In `cat missing 2>&1 >out`, stderr retains the
original stdout. A foreground line such as `>empty` needs no child.
Open failures report the target on the original console and return 1.
After binding, startup diagnostics use the selected stderr (127 or 126).

An ordinary output open creates or truncates immediately. For example,
`cat >out <missing` can leave an empty out even when no child starts.
All echo redirects use ordinary streams. Truncation keeps existing append handles connected. Write failure can leave an empty or partial file. The Shell
validates echo escapes before opening targets. Direct feedback into a
nonempty input file is rejected by cat, grep, uniq and sort, and by head and tail when
selecting lines. With one input wc finishes
reading before writing, so `wc <f >>f` is valid. With multiple inputs all
three filters skip any operand sharing stdout's file identity, report it
on stderr and return failure. This includes stdin supplied via `-`.

The tee worker commits its own target. The Shell still commits writable
redirections and other writable jobs after completion or failed setup,
including lookup errors. Stopped jobs defer the commit until termination.
A failed save turns success into status 1 and reports the original command
status. Background jobs report save errors in their completion notices.

## Pipelines

Stages share the process, completion and pipe budgets. Examples include `ls | grep txt | wc` or `ps | wc &`.
Quote or escape literal operators. Only display builtins may start a foreground pipeline.
Each stage accepts file redirects. For example, `cat <in | grep key 2>err | wc >out`
sends the count to out and grep diagnostics to err. The Shell validates
arguments, target spellings and command restrictions before construction, creates
the last stage as group leader and attaches earlier stages in reverse order.
All start together. A failed launch cancels the parked group. Each stage keeps
its own terminal client and stderr. The Shell closes intermediate WAIT handles
and pipe endpoints immediately after delegation. The last stage determines
the result once all members finish. If any stage received write rights, the
Shell commits on group completion even if another stage failed.

Pipe endpoints supply the initial bindings. A stage then applies redirects
left to right. In `cat missing 2>&1 >out | wc`, wc counts the diagnostic.
With `cat missing >out 2>&1 | wc`, wc sees EOF and out receives the diagnostic.
Pipeline echo always uses ordinary streams. File opens across stages follow
reverse construction order. A later failure can leave a created or truncated
file. A startup diagnostic bound to a parked pipe goes to the Shell's original
stderr after rollback so it cannot block waiting for an unstarted reader.

## Input and task results

The Shell owns the editable line and history recall.
The frontend displays acknowledged edit frames. Workers may use backend
canonical editing and echo.
Ctrl+C at the prompt clears the unfinished line and retains code130/reason3;
during a processed command it cancels the foreground group. The kernel restores
the surviving Shell's foreground at final member cleanup. Queued typeahead is cleared during foreground transfer. Wait for the next prompt
before entering another external command. See [shell-editing.md](shell-editing.md)
for editor input handling.

Normal worker completion preserves its signed exit code and reason1. Cancel
maps to code130/reason3, fault to 128+vector/reason2 (#UD gives134), other
termination to137. Syntax/usage errors use2, unknown commands or missing images 127, other startup
failures 126 with reason0 and the negative startup status. `status` leaves the
retained result unchanged. Ctrl+D commits an unfinished line, executes it, then
requests exit with the retained code. With active jobs, both Ctrl+D and
exit warn once. Repeat either to confirm. Another command resets confirmation. The console host starts a new session when the Shell exits.

stdin, stdout and stderr are atomically bound directional session handles.
Display output shares one terminal stream. Commands write data to stdout and diagnostics to stderr, including usage errors in a pipeline.

## Job control

A trailing unquoted, unescaped `&` starts a worker or external program in the
background. Shell builtins run synchronously. Each active job in the 64-slot table holds one
WAIT handle until the group ends. Ctrl+Z in processed mode returns the prompt
and keeps the stopped job. The job text contains only that pipeline from
the original line, including a trailing `&` when present.
Without an ID, fg and bg select the most recently
stopped or backgrounded job. A background reader stops again until fg gives
it the terminal. Use fg followed by Ctrl+C to cancel it.

Use `kill PID` to cancel a single running or stopped process. Give one
positive decimal PID (1 through 4294967295). Job slots from `jobs`, signals
and signed numbers are unsupported. Use this builtin in the foreground
without pipes or redirects. Rejected redirects do not create files.

The kernel checks the caller against the target's parent and session manager.
The Shell can cancel its direct children. It cannot cancel itself, and seeing
a PID in `ps` grants no authority. A missing or unauthorized target returns 1.
Invalid syntax or execution context returns 2.

Status 0 means the kernel accepted the request. Other pipeline members can
keep running or encounter EOF or a broken pipe. Even if the leader exits
first, the job keeps its slot until the group finishes and the Shell reports
completion. Use `fg` and Ctrl+C to cancel the entire job.

At the prompt, the Shell waits for input or job changes. During a foreground
command it waits for any job. Completed jobs that could write, including
programs inheriting a writable workspace, trigger a directory commit even
on cancellation, faults or nonzero exit. Background notices including save failures are held
until the prompt is available and leave the retained foreground result intact.
Confirming exit cancels all active groups before waiting for their cleanup.
The waits share a 5000-tick budget. After cleanup the Shell combines pending
writes into one commit. Cleanup or save failure returns to the prompt for retry.
Unexpected loss of the Shell can still leave unconfirmed changes. The console
host cannot verify both cleanup and outstanding writes for a lost session,
so the next Shell does not unconditionally commit on startup.

## Verification

`tests/host/test-pvsh.js` checks parsing and expansion. `test-shell-redirect.js`
exercises the live Shell on a private volume, including write and commit failures.
`test-shell-chain.js` covers conditional execution, builtin output and pipeline
cleanup. Use `test-console.js --jobs` for single-PID cancellation and
`test-console.js --lists` for keyboard and job interactions.
The [text console checks](text-console.md#验证) exercise startup, editing and
history, workspace commands, cancellation and restart. Run `regression.ps1`
with `-Suite shell-waits` to check blocking I/O and foreground handoff.

See [Shell commands](shell-tools.md), [line editing](shell-editing.md) and
[workspace writes](workspace-shell.md) for their individual contracts.

`run` remains unavailable. `ps` uses the session-visible process list; `status` displays the last completion elapsed/user/system microseconds.

## Interactive history

Local console history starts in memory. Use **history on** to enable persistence in ~/.pvsh_history. A leading space excludes a line from history. Raw input before expansion may contain secrets. Remote requests and ShellBridge sessions never save history automatically.

The session retains 64 records, each shorter than SHELL_LINE (1024 bytes). A normal exit or **history save** merges up to the latest 64 pending lines with the current file. Old complete records are evicted to keep the file within 65536 bytes. The PVH1 header stores an on/off flag and an eight-digit hex generation. Invalid headers, incomplete lines and invalid editor input prevent loading or overwriting the file. Loading never executes a line.

**history clear** clears memory and disk records. **history off** clears disk records and stops persistence. Both invalidate older pending sessions. The Shell observes the existing file, stages a replacement and checks both the file and the volume before publishing. Concurrent changes stop the save. Publication clears pending entries before volume commit so retrying a failed commit cannot append the same suffix again. A volume commit can include another session's pending changes. Forced termination can lose unsaved lines.
