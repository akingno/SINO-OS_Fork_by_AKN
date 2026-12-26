#ifndef SINO_BOOT_RAMDISK_H
#define SINO_BOOT_RAMDISK_H
#include "boot-layout.h"
#include "mm/layout.h"
struct BootHandoff {
  u32 address, bytes;
  u8 uuid[16];
};
static_assert(sizeof(BootHandoff) == 24 && RAMDISK_BASE + BOOT_SYSTEM_LIMIT <= BOOT_POOL_START,
              "boot memory layout");
inline const BootHandoff& boot_handoff() {
  return *reinterpret_cast<const BootHandoff*>(BOOT_HANDOFF);
}
#endif
