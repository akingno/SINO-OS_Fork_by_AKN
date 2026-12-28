# Shell workspace

The trusted console host grants gsh a single root. The Shell changes to
`/home/user` and displays `gsh:~ $`. The system volume contains `/boot` and
`/apps`. The data volume mounts at /home. Both gsh and its workers run with
caps=0. gsh uses EXECUTE for image selection and DELEGATE for limited gcmd
grants. External programs inherit the root and a cwd snapshot. Standard
streams remain explicit.
Applications call CommitWorkspace after their own successful mutations.

Simple trailing `echo text >path` and cp use private staging inodes and replacement publication. `echo >>` appends to the existing inode. Other [redirects](user-shell.md#single-command-redirection) use sequential file streams. Successful mutation commands commit the data volume before reporting success. Failed publication preserves the old target. A failed commit after publication reports unconfirmed durability. Cancellation releases the private inode through the normal fenced cleanup path.

If data selection or writable admission fails, the system still starts with a read-only workspace and reports the cause. System-volume failure stops startup. There is no RAM filesystem or old snapshot fallback.

Developer and release launchers use `data-ext2.img` created on first use by new-data.ps1. The previous data.img remains untouched. Dirty images go through the documented offline host check before writable startup. No manual sync command or automatic in-kernel repair is supplied. See [startup](ext2-startup.md), [commands](shell-tools.md) and [implementation evidence](ext2-c-implementation.md).
