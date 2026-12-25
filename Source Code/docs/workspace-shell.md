# Shell workspace

The trusted boot console host obtains `/home/user` and an independent immutable `/boot` execution grant. gsh and gcmd run with caps=0. The session pins its workspace authority; requests can only attenuate that authority. IX_SHELL=3 and IX_COMMAND=4 remain active; the former reader/writer/boot-tool values 5–8 return S_INVALID.

The Shell holds a root handle and a cwd path, not a kernel global cwd. `/` in the workspace means `/home/user`; a raw path is resolved before changing cwd. `/boot` reads and copies use a separate read-only grant and cannot acquire write rights.

`echo >` and cp use private staging inodes and replacement publication. `echo >>` appends to the existing inode. Successful mutation commands commit the data volume before reporting success. Failed publication preserves the old target; publication followed by failed commit reports unconfirmed durability. Cancellation releases the private inode through the normal fenced cleanup path.

If data selection or writable admission fails, the system still starts with a read-only workspace and reports the cause. System-volume failure stops startup. There is no RAM filesystem or old snapshot fallback.

Developer and release launchers use `data-ext2.img` created from the packaged empty-data.ext2 template. The previous data.img remains untouched. Dirty images go through the documented offline host check before writable startup. No manual sync command or automatic in-kernel repair is supplied. See [startup](ext2-startup.md), [commands](shell-tools.md) and [implementation evidence](ext2-c-implementation.md).
