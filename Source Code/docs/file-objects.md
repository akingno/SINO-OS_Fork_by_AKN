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

## Installed execution view

P2 stays non-executable. The ordinary image has no installer. ShellBridge
only admits a fixed private fixture. On the remote image the original
console owner transfers an unshared Stage or selects a previously verified
version. The kernel checks authority by process identity, never by name.
The mounted view uses one slot. Names allow 26 bytes plus .xqtb and NUL.
The original directory grants, PATH and privileged program identities apply.

### Publication and recovery

A new payload is verified as an unlinked Stage. The installer checks the
actual size, SHA-256, static ELF32 layout and Pavonis Note. It publishes a
fresh P2 inode under the operation ID, commits it, then checks the published
change ticket and unique link under the volume and ordered node locks.
Sealing the live node blocks writes, truncation, replacement, rename and
unlink through all ordinary aliases. Only the kernel's internal retirement
context may replace or unlink the exact pinned sealed object. It cannot
modify file contents.

The selection is a separate copy-on-write snapshot at /home/.pavonis-state.
Format 1 starts with four little-endian u32 values (0x31435056, 1, 180, 0),
followed by ordered protocol 2 InstallManifest records, then HMAC-SHA256
over header and records. The random 32-byte key is embedded only in the
remote kernel and its private build products. Protect the image and these
products. The threat model excludes possession of that key and offline
rollback of a complete previously authenticated volume. There is no
hardware anti-rollback counter. A different kernel build cannot authenticate
the old catalog without a separate migration.

The writer serializes validated events, stages a new snapshot, compares
the old pinned object and its change ticket, then seals the new binding
while holding the publication locks. Only a confirmed commit permits the
in-memory directory switch. The ext2 dirty marker and device flush remain
authoritative. A failed commit after publication disables further changes
until recovery. Ordinary unselected bytes cannot grant execution. Errors
can leave unreferenced data files on disk. Recovery never deletes an
untrusted path merely because it resembles an operation ID.

Before admitting user processes, authenticate the whole snapshot, replay
only matching per-name generations, then verify and pin each retained file.
Any failure leaves the installed view empty and the original shell available.
The successful receipt history and selection survive clean restarts. A
candidate remains out of lookup until selected. Selection is also the
rollback mechanism. A revision is the generation of its upload. Each
successful change consumes one u32 generation. View keys are history
ordinals plus one, independent of paths or reusable inode numbers.

### Lifetime and costs

Like Unix unlink, revocation removes the name before the final reader is
gone. A captured executable retains its exact view node during the load.
The process retains another reference through exit cleanup. Old versions
are available for rollback until uninstall. Uninstall first commits the
revocation, then unlinks matching sealed payloads. The last view reference
returns the underlying ext2 pin through the same reclamation fence.
The view can only be backed by ext2 data, bounding nested release to two
levels. Services and future mappings must acquire the same kind of pin
before retaining a version independently of a process.

The history is append-only in memory. One operation consumes one small
record, and updates rewrite the authenticated history. Physical memory,
P2 space, and 32-bit ordinals limit retention. There is no automatic
history pruning. File data is streamed through a page buffer. Boot requires
reading all retained payloads. Enumeration is a live snapshot of each row,
so a PID may exit during a query.
