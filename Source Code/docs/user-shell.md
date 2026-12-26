> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# User Shell

At boot, the [text console](text-console.md) starts strict `/boot/gsh.snx`
through [root creation](interactive-runs.md). The Shell opens a
[writable workspace](workspace-shell.md).

## Authority and paths

The console host uses compatibility policy with caps=0 and holds a kernel-issued
workspace grant. The Shell and external tools use PROCESS_STRICT with caps=0.
The Shell receives an explicit grant for `/home/user`. In the Shell, `/` means
that grant's root, not the global filesystem root. `pwd` and the prompt show
this logical path. Each Shell owns its own relative cwd and open directory
reference. There is no kernel-global chdir or environment inheritance.

A path argument beginning with `/boot` selects the read-only boot volume
instead. The read-only file commands, the `cp` source accept it; `cd`
and all other path arguments reject it. `~` and `/home/user` name the grant root.

`cd` resolves raw `.`, repeated separators and `..`; traversal above the grant
root is rejected. Absolute paths restart at the grant root. Paths including NUL
fit 4096 bytes. A failed open preserves the old cwd; successful navigation opens
the new directory before closing the old reference. Existing VFS open-reference
Busy rules apply while a directory is held.

gsh selects `gcmd.snx` for the tools in [shell-tools.md](shell-tools.md).
The tool name remains argv[0]. Each worker gets only its required directory rights.
An explicit `/boot/` image runs with terminal streams and no directory grants.
For example, `/boot/hello.snx one two` passes two strings in the verification image.
The Shell strips only the exact prefix and lets VFS resolve the remainder.
Unknown names and missing images give 127. Denied execution and load errors give 126.
There is no PATH search yet.

## Commands and syntax

| Command | Behavior |
| --- | --- |
| `help` | List builtins and tools |
| `pwd` | Print logical cwd |
| `cd [path]` | Change cwd; omitted path selects grant root |
| `clear` | Clear the console scrollback and redraw the prompt |
| `history` | Print the last 16 submitted nonempty lines, including itself |
| `status` | Print retained signed code, completion reason and startup status |
| `exit [0..255]` | Exit with explicit code or retained last code |
| `echo [args...]` | External tool prints arguments separated by spaces |
| `ls [-a\|-l\|-la\|-al] [path]` | List cwd or another granted directory |
| `cat path` | Display a file as safe text, without pagination |

Lines contain at most 1023 bytes, up to 16 arguments and a 3072-byte argv block.
Single/double quotes preserve spaces and empty arguments; adjacent quoted and
unquoted fragments concatenate. Backslash escapes the next byte except inside
single quotes. UTF-8 argument bytes are preserved. Unterminated quotes, trailing
escapes, embedded NUL and unsupported control bytes are syntax errors.
The Shell accepts one unquoted `>` or `>>` for echo in a writable session.
Other unquoted shell operators and variable expansions remain unsupported.
For example, `args "" "a b"` passes two arguments after
the command name, one empty and one containing a space.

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
exits with the retained code. The console host starts a new session when the Shell exits.

stdin, stdout and stderr are atomically bound directional session handles.
Display output shares one terminal stream. The Shell observes the leader's result with `WaitJob` and closes its WAIT handle.

## Verification

`tests/host/test-gsh.cpp` checks the shared parser, path and integer helpers.
The [text console checks](text-console.md#验证) exercise startup, editing and
history, workspace commands, cancellation and restart. Run `regression.ps1`
with `-Suite shell-waits` to check blocking I/O and foreground handoff.

See [Shell commands](shell-tools.md), [line editing](shell-editing.md) and
[workspace writes](workspace-shell.md) for their individual contracts.

`run` and `kill` are removed. `ps` uses the session-visible process list; `status` displays the last completion elapsed/user/system microseconds.
