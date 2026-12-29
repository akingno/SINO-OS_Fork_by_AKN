#ifndef PAVONIS_BOOT_HANDOFF_H
#define PAVONIS_BOOT_HANDOFF_H
#include "boot-layout.h"
#include "mm/layout.h"
struct BootHandoff {
  u32 address, bytes;
  u8 uuid[16];
  u32 slot;  // 0..3 for ATA, 0xffffffff for the BIOS memory copy
};
static_assert(sizeof(BootHandoff) == 28 && BOOT_DIRECT_END == mm::KernelStackBase,
              "boot memory layout");
inline const BootHandoff& boot_handoff() {
  return *reinterpret_cast<const BootHandoff*>(BOOT_HANDOFF);
}
#endif
