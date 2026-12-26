# SINO.img boot layout

The build produces one bootable raw hard disk image. QEMU uses the third IDE
slot (index 2) with bootindex=1. Personal data normally lives on IDE0.
For legacy BIOS USB boot, use Rufus in DD mode or dd on the whole device.
**Writing the image destroys all data and partitions on the target drive.**
The automated USB and SATA checks use QEMU. Native UEFI boot is unsupported.

## Disk layout

All LBAs use 512-byte sectors. See src32/boot-layout.h and tools/boot-image.js.

| LBA | Contents |
| --- | --- |
| 0 | MBR, disk ID at byte 440, partition table at 446, signature at 510 |
| 1–8 | 4 KiB loader, loaded at physical 0x10000 |
| 9 onward | Kernel, loaded at 0x11000, up to 380 KiB |
| 2048 onward | Active type 0x83 partition containing [ext2](ext2-images.md) with 4 KiB blocks |

The MBR reserves bytes 0–439 for code and parameters. SINOHD01 at offset 384
precedes four little-endian u32 fields (kernel LBA, kernel bytes, system LBA,
system bytes) and the 16-byte system UUID. The builder sizes the partition
from the file manifest. Its size determines the end of the image.

## Memory and volume identity

The loader uses BIOS EDD reads of at most 32 KiB via 0x70000, with up to
three attempts per read. A failed read stops boot with a visible error.
It checks the E820 range and loads the entire system partition at 2 MiB.
The 50 MiB limit keeps it below the page allocator at 52 MiB. The handoff
at 0x4f20 gives the kernel the physical base, byte length and UUID.

QEMU exposes a writable IDE device. The kernel mounts the memory copy
read-only and excludes the system UUID and SINO-SYSTEM label from data
selection. See [volume selection](volume-selection.md). Disk boot tests
compare the backing image after shutdown and exercise USB removal.
