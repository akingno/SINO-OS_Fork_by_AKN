# Shell commands

The production image contains conhost, gsh and gcmd. `user/shell_commands.h` is the shared help, alias and completion catalog. All command workers are strict caps=0 processes with explicitly attenuated directory grants; gcmd handles the retained external commands.

| Commands | Behavior |
| --- | --- |
| ls, cat | List entries and stream safe text; resolve paths under one root including /boot, /apps and /home. ls preserves directory `/` suffixes, escapes names and continues after an entry metadata error. |
| echo | Text output, -n/-e, replacement `>` and append `>>`. |
| touch, mkdir, rmdir, rm | Create without truncating, create one directory, remove an empty directory, remove one non-directory entry. No recursive operations. |
| cp | Stream to a new file or stage replacement, including /boot sources. Same-file copies are rejected. |
| mv | Rename within the same mount; existing targets are not overwritten. |
| ps | Show processes in the session. |
| dmesg | Show the last 20 log lines or specify a positive count. See [crash reports](crash-reports.md). |
| calc | Evaluate a quoted expression with 15 significant digits. See [floating-point SDK and examples](floating-point.md). |
| help, pwd, cd, clear, history, status, exit | Shell builtins; cd changes a path beneath the workspace anchor. Exiting restarts the console Shell. |

Aliases are DIR/dir/LS→ls, TYPE/type/CAT→cat, cls→clear, md→mkdir, del→rm, copy→cp and ren→mv. Removed tools and diagnostic commands are absent from help, completion, routing and product packaging. Tests use their own probes and private host control channel.

Successful mutations commit before returning success. A failed commit reports unconfirmed persistence. Read-only fallback reports its mode and rejects writes. Names, offsets and file data use the [VFS contract](vfs-core.md); the terminal display remains ASCII. See [workspace semantics](workspace-shell.md) and [C evidence](ext2-c-implementation.md).
