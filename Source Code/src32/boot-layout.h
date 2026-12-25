#ifndef SINO_BOOT_LAYOUT_H
#define SINO_BOOT_LAYOUT_H
#ifdef __cplusplus
extern "C" {
#endif
/* Shared by C, the image builders and NASM command-line definitions. */
#define BOOT_SECTORS 5760
#define BOOT_TRACK_SECTORS 36
/* Boot sector + 4 KiB loader + kernel up to the loader's 0x70000 bounce buffer.
 * Kernel starts at 0x11000, leaving 380 KiB; the reserved load ends at 0x70000. */
#define BOOT_RESERVED_SECTORS 769
#define BOOT_SYSTEM_START_SECTOR 770
#define BOOT_SYSTEM_SECTORS 4990
#ifdef __cplusplus
}
#endif
#endif
