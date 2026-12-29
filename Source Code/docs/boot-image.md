# PAVONIS.img boot layout

The build produces one bootable raw hard disk image. QEMU uses the third IDE
slot (index 2) with bootindex=1. Personal data normally lives on IDE0.
For legacy BIOS USB boot, use Rufus in DD mode or dd on the whole device.
**Writing the image destroys all data and partitions on the target drive.**
The automated USB and SATA checks use QEMU. Native UEFI boot is unsupported.

## HP experimental USB image

Run from the repository root on the Windows build host.

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -RamOnly -SerialLog -DebugLog
node "Source Code/tests/host/test-boot.js" --ram --list
node "Source Code/tests/host/test-boot.js" --ram "<printed build directory>"
~~~

The dedicated ram-* directory holds PAVONIS-ram.img, build.json, boot-manifest.json,
the matching kernel and user symbols, and the ext2 sidecars. Confirm storagePolicy
is RamOnly, imageBytes is the exact raw file size, bootImageSha256 matches the
image, and the build ID matches the saved symbols. Only the raw image goes on
the experimental USB device. Keep the build directory for serial.ps1. This
build skips the ordinary release launchers. BuildOnly never writes a USB device.

RamOnly always reads the BIOS boot drive through EDD. The Loader omits
the legacy IDE scan. Its final four bytes identify RAM1 or AUT1. The kernel
requires a memory handoff, checks and reserves the complete range and
validates the system UUID. The ATA driver is excluded, IRQ14/15 remain
masked, and data discovery is disabled. The existing /home/user on the
immutable root remains readable. There is no runtime USB access. The serial
log records the slot, physical base, size and UUID. The firmware can still
enumerate devices before entering PAVONIS.

For a physical trial, first check the independent Linux recovery stick and
remove it. Identify a separate disposable USB device by model, capacity and
connection. Confirm the target with the owner before overwriting it. Write
the raw image to the whole experimental device, flush, reconnect and hash
exactly the first imageBytes bytes against bootImageSha256. Stop on any
mismatch. Start serial capture before choosing USB Hard Drive in the BIOS
one-time boot menu. Leave the internal SATA mode unchanged.

## Disk layout

All LBAs use 512-byte sectors. See src32/boot-layout.h and tools/boot-image.js.

| LBA | Contents |
| --- | --- |
| 0 | MBR, disk ID at byte 440, partition table at 446, signature at 510 |
| 1–8 | 4 KiB loader, loaded at physical 0x10000 |
| 9 onward | Kernel, loaded at 0x11000, up to 380 KiB |
| 2048 onward | Active type 0x83 partition containing [ext2](ext2-images.md) with 4 KiB blocks |

The MBR reserves bytes 0–439 for code and parameters. PAVOHD01 at offset 384
precedes four little-endian u32 fields (kernel LBA, kernel bytes, system LBA,
system bytes) and the 16-byte system UUID. The builder sizes the partition
from the file manifest. Its size determines the end of the image.

## Memory and volume identity

The loader uses BIOS EDD reads of at most 32 KiB via 0x70000, with up to
three attempts per read. A failed read stops boot with a visible error.
The MBR remains intact at 0x7c00. In Auto mode the loader compares all 512 bytes with
sector zero of each legacy IDE position using bounded polling. The handoff
at 0x4f20 contains the physical base, ext2 byte length, 16-byte UUID and a
32-bit IDE index. For a unique match, the base is zero. The kernel checks
the MBR layout on that device and opens partition 1 read-only. The expected
start, type, ext2 size, label and UUID must match before mounting the root.
A read error propagates to the caller through the ordinary ATA path.

No match or multiple matches select the BIOS copy (index 0xffffffff). The
loader places only the file system contents in the highest page-aligned
usable E820 span below the kernel stack window at 1012 MiB. Frame metadata
and both buddy pools exclude that range while keeping the direct mapping.
The allocator starts at 4 MiB, reclaiming 48 MiB on IDE boots.

**Auto mode clone limitation.** Neither an MBR nor a UUID authenticates the contents.
A USB boot with one identical IDE clone may use that clone. Disconnect
clones before boot if the exact physical source matters. Multiple matches
force the BIOS copy. QEMU exposes writable devices, so the kernel excludes
the system UUID and PAVO-SYSTEM label from [data selection](volume-selection.md).

## One disk with separate system and data partitions

Use Linux with a stopped, unmounted target. Verify the whole device and
partition names with `lsblk`. The examples assume 512-byte sectors, legacy
BIOS, a disk larger than 1 GiB and a regular PAVONIS.img from this build.
The first partition spans [1 MiB, 1 GiB), leaving 1023 MiB for ext2. The
builder rejects images crossing the data boundary. The kernel allows
larger partitions and checks actual device and filesystem bounds.

**Initial installation erases the entire target.** Replace /dev/sdX with
the verified device. Check the partition table before formatting partition 2.

```sh
dd if=PAVONIS.img of=/dev/sdX bs=1M conv=fsync
printf '2048,2095104,83,*\n2097152,,83\n' | sfdisk --wipe never --wipe-partitions never /dev/sdX
sfdisk -l /dev/sdX
mke2fs -t ext2 -L PAVO /dev/sdX2
```

**Upgrade only an existing installation with this exact layout.** Verify
the first partition starts at 2048 and the second at 2097152. Stop on any
error. Preserve bytes 440–511 (disk ID and partition table) and all data
from 1 GiB onward. The update is not atomic. Keep a separate copy of
important data before modifying physical media.

```sh
(
  set -e
  test "$(stat -c %s PAVONIS.img)" -le 1073741824
  dd if=PAVONIS.img of=/dev/sdX bs=440 count=1 conv=notrunc,fsync
  dd if=PAVONIS.img of=/dev/sdX bs=512 skip=1 seek=1 count=2047 conv=notrunc,fsync
  dd if=PAVONIS.img of=/dev/sdX bs=1M skip=1 seek=1 conv=notrunc,fsync
)
```

The demand boot test uses a private regular file under WSL Debian. It uses
the same partition geometry and writes, adding conv=notrunc to the initial
copy and formatting via mke2fs offset because there is no partition device.
Development and release launchers continue to use separate image files.
