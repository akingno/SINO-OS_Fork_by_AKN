#ifndef PAVONIS_TASK_LIMITS_H
#define PAVONIS_TASK_LIMITS_H

namespace task {
inline constexpr int MaxProcesses = 64;
inline constexpr int MaxThreads = 64;
inline constexpr int GlobalThreads = 1024;
inline constexpr unsigned ThreadSlotBits = 11;
inline constexpr unsigned ThreadGenerationLimit = 0x7fffffffu >> ThreadSlotBits;
}

#endif
