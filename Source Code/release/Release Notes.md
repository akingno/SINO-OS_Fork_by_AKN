# Pavonis OS 0.14.12 / Development Preview

PAVONIS boots from the PAVONIS.img BIOS hard disk image into an 80×25 VGA text Shell. On Windows,
`Start PAVONIS.cmd` uses QEMU and keeps personal files in `Data/data-ext2.img`.
The default profile is 4096 MiB RAM and one virtual CPU.

## Changes in this preview

- The loader, kernel log, PavoShell, `pavofetch` and image manifest share the product version.
- The legacy loopback network has been retired. Serial development remains available.
- Only data volumes labelled `PAVO` are eligible for use. Back up and check older
  ext2 data volumes offline before relabelling. See [Getting Started](<Getting Started.txt>).
- Before building, move any `SINO_EXT2_READONLY` and `SINO_EXT2_UUID` settings to
  `PAVONIS_EXT2_READONLY` and `PAVONIS_EXT2_UUID`. The old settings are ignored.

## Capabilities

- Ring 3 Shell and file tools with command history, completion and explicit workspace rights.
- Read-only ext2 system volume and writable ext2 data volume; successful Shell changes commit and flush automatically.
- Private process page tables, guarded stacks, checked user buffers, demand-paged anonymous memory and memory-pressure reclamation.
- Native XQTB executables, directory grants, streams, pipes, text sessions and blocking waits.

## Supported configuration

- 32-bit x86 BIOS with standard VGA and PS/2 in QEMU.
- ASCII display and US keyboard input. Files and filenames retain their UTF-8 bytes.
- 64 user process slots plus the kernel process; 1024 global thread slots, 64 thread records and up to 255 handles per process. The global pool holds 1024 objects.
- VFS supports 255-byte names, 4096-byte path buffers and 64-bit file lengths and offsets. IDE disks with 512-byte logical sectors can use LBA48 above the 128 GiB boundary. New disks default to 1 GiB sparse ext2.
- The guest has no network stack. Serial development remains available.

See [Getting Started](<Getting Started.txt>) for the launcher and the accompanying LICENSE for the MIT terms.
The [source repository](https://github.com/akingno/SINO-OS_Fork_by_AKN) includes the project MIT and bundled NASM notices.
