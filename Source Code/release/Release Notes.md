# PAVONIS 0.10 / AKN Fork Development Preview

PAVONIS boots from the PAVONIS.img BIOS hard disk image into an 80×25 VGA text Shell. On Windows,
`Start PAVONIS.cmd` uses QEMU and keeps personal files in `Data/data-ext2.img`.
The default profile is 4096 MiB RAM and one virtual CPU.

## Capabilities

- Ring 3 Shell and file tools with command history, completion and explicit workspace rights.
- Read-only ext2 system volume and writable ext2 data volume; successful Shell changes commit and flush automatically.
- Private process page tables, guarded stacks, checked user buffers, demand-paged anonymous memory and memory-pressure reclamation.
- Native XQTB executables, directory grants, streams, pipes, text sessions and blocking waits.
- Loopback IPv4, ICMP, UDP and TCP, with DNS and HTTP checks on loopback.

## Supported configuration

- 32-bit x86 BIOS with standard VGA and PS/2 in QEMU.
- ASCII display and US keyboard input. Files and filenames retain their UTF-8 bytes.
- 64 user process slots plus the kernel process; 1024 global thread slots, 64 thread records and 24 handles per process.
- VFS supports 255-byte names, 4096-byte path buffers and 64-bit file lengths and offsets. IDE disks with 512-byte logical sectors can use LBA48 above the 128 GiB boundary. New disks default to 1 GiB sparse ext2.
- Network services are limited to loopback.

See [Getting Started](<Getting Started.txt>) for the launcher and
[licensing](<../../Documentation/Licenses/Fork-Provenance.md>) for the
project MIT and bundled NASM notices.
