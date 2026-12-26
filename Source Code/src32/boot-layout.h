#ifndef SINO_BOOT_LAYOUT_H
#define SINO_BOOT_LAYOUT_H
// Shared by NASM, the image builder and the kernel. All disk LBAs use 512 bytes.
#define BOOT_PARAMS 384
#define BOOT_HANDOFF 20256
#define BOOT_LOADER_BYTES 4096
#define BOOT_KERNEL_LIMIT 389120
#define BOOT_SYSTEM_START_SECTOR 2048
#define BOOT_SYSTEM_LIMIT 52428800
#endif
