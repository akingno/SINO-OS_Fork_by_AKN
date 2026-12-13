#ifndef SINO_DISK_LIMITS_H
#define SINO_DISK_LIMITS_H
#include "types.h"

namespace ata {
constexpr u32 SectorBytes = 512;
constexpr u32 Lba28Sectors = 0x10000000u;
constexpr u32 PollIterations = 8000000;
}
#endif
