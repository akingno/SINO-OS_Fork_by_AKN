# File and directory objects

10.2 C uses `filesys.cpp` as the Object/handle adapter for VFS OpenFile and the v2 request executor. There is one implementation; RAM nodes, whole-file calls and v1 execution have been removed. Detailed ABI and lifetime contracts are in [VFS core](vfs-core.md) and [C implementation record](ext2-c-implementation.md).

## Working directory API

`GetCwd(buffer, capacity)` copies an absolute logical name including NUL. A short buffer returns S_LIMIT without partial output. `Chdir(path)` changes the process directory only on success. Both return S_NOTFOUND without a process directory context.

`Open(path, rights, flags)`, `Remove(path, directory)` and `Rename(from, to)` use the reserved FS_AT_CWD selector (0x7fffffff). Both rename paths use one snapshot. Mixing this selector with a real handle in a rename is invalid. Real directory handles retain their original OpenAtV2 boundary. Use OPEN_DIRECTORY with FS_ENUM for listing, OPEN_CREATE for creation, and CommitWorkspace for explicit volume durability. Keep the startup handles open while using these helpers or creating descendants.

## Single-root process setup (11.3 phase 0-5)

The trusted console host can request the namespace root with
`SYS_WORKSPACE(0, 0, 0)`. Only this bootstrap caller
can obtain that grant. To create the initial shell, pass the handle as the
image directory and process directory, use the relative image name
`boot/pvsh.xqtb`, pass FS_RIGHTS and zero both reserved words. The
controlled shell starts in /home/user. StartDirectory returns the sole
root handle. SYS_START_DIRECTORY rejects nonzero selectors.

A strict child receiving only a directory with FS_LOOKUP starts at the
root of that grant. INHERIT_FS shares the parent's pinned snapshot until
either process changes directory. FS_AT_CWD works for open, remove,
rename, FileStageV2 and ProcessCreateSpec.image_directory. The image
is resolved using the creator's authority before the child receives its
own root. Absolute paths start at the granted root. Relative paths start
at the pinned cwd. Attempting to walk above the grant returns S_DENIED.
For directory commit, open a directory on the modified volume with
FS_COMMIT. CommitWorkspace opens /home/user for this purpose. Callers confined to a data subtree can use DirectoryCommitV2 on their own grant. The namespace root itself is on the read-only system volume.

Mounts default to no execution. The system mount explicitly permits it
and remains read-only. Data stays non-executable even when the directory
grant includes FS_EXECUTE. The final resolved file determines mount
policy. Only direct kernel launches in the private ShellBridge build
may load data images. User process creation still checks the captured
node in that build.

## Authority

A feature bit grants no authority. Strict callers receive directory handles through explicit grants or INHERIT_FS. FS_READ=1, WRITE=2, LOOKUP=4, ENUM=8, CREATE=16, REMOVE=32, COMMIT=64, DELEGATE=128 and EXECUTE=256 are independent. Delegation requires DELEGATE and can only reduce rights. The trusted console host obtains / through SYS_WORKSPACE. The final mount enforces write and execution restrictions. GrantDirectory remains an ambient compatibility entry guarded by policy; strict programs cannot use it to obtain authority.

StartDirectory returns the handed-in handle, not a new duplicate. Closing it does not recreate authority. OpenAt resolves a relative raw path beneath its anchor, with no global cwd. Names are case sensitive, at most 255 bytes; paths including NUL fit 4096 bytes. `..` cannot escape the anchor. Symlinks and unsupported special inodes are reported as unsupported. Trailing slashes require a directory.

## Sequential streams

`FileStream(file, mode)` derives a directional capability from a live regular
FILE handle. Each derivation starts at offset zero. Dup and explicit child
bindings share that stream's position. Closing the source handle is safe.
The stream owns one reference to the FILE object. Its last release drops that
reference under the same cleanup owner, so the final OpenFile close and
reclamation fence still follow normal VFS rules. A stream cannot be passed to
the positioned file, directory or publication APIs. Use DirectoryCommitV2
on the affected volume when durability is required. In the Shell,
[`2>&1`](user-shell.md#single-command-redirection) takes the current stdout
binding. Reopening the same path separately would give a different position.

The kernel pins the stream before preparing user memory. It snapshots writes
and reserves their reclamation fence before locking the shared position.
The position mutex precedes the VFS volume and node locks. Only a confirmed
prefix advances sequential writes. Append uses FILE_IO_APPEND at offset zero
on every backend operation. Separate append calls can interleave.

Reads keep the position mutex until delivery. On the single non-preemptible
kernel CPU, a resident-only permission check and copy have no scheduling point
between them. Invalid destinations receive no bytes and leave the position
unchanged. A closed address-space gate or missing backing page releases the
lock before recovery. The retry reads afresh at the then-current position.
No operation looks up a possibly reused handle after sleeping.

## I/O and publication

FileIoV2, FileStatV2, FileStageV2 and CommitInfoV2 use 64-bit offsets, sizes, identities and change numbers. The 64 KiB limit applies to a single I/O call, not the file. Callers resume at the returned byte count. A failed ATA read contributes only previously confirmed groups (single sectors in ordinary mode). A failure within the first group can yield an I/O error with zero bytes. Incomplete cache fills are discarded. APPEND passes offset zero and chooses EOF under the node/volume lock. Directory v2 enumerates bounded pages without an implicit stat per entry.

Stage keeps an observation of the target identity and change. Publish swaps in a new inode; old open handles and other hard links continue to refer to the old inode. Unlink does not invalidate an already opened file. The final reference hands disk reclamation to the budgeted worker through a ReleaseFence. Completion waits for cleanup or explicit failure handoff.

FileCommit/DirectoryCommit confirm the affected volume, including data, metadata and flush. Successful publication followed by failed commit remains published but is not confirmed durable. No full unmount/shutdown protocol is provided in Stage 10. See [ext2 write ordering](ext2-write-order.md).

Retired SYS_READ/WRITE/MKDIR/REMOVE/LIST/SYNC/MOVE/OPEN_PATH numbers return S_INVALID. Historical v1 request sizes are rejected, and their structures exist only in negative test fixtures. SystemInfo.max_file is reserved zero.
