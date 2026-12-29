#ifndef PAVONIS_MM_TEST_FAULT_H
#define PAVONIS_MM_TEST_FAULT_H
#ifdef PAVONIS_SHELL_BRIDGE
#include "../types.h"

// 仅供只读启动卷上的指定探针使用；不提供用户态控制接口。
namespace mmtest {
enum class Stage : u32 {
  None = 0, Image = 1, Table = 2, Anonymous = 3, ReclaimData = 4, Vma = 5, Fragment = 6,
  ThreadPublish = 7, HighFallback = 8, MigrationHigh = 9, TablePressure = 10, Stack = 11, Bss = 12,
  PipePage = 13
};
void arm(const u32* owner, Stage stage, u32 allowed, bool repeat = false, Stage next = Stage::None);
bool fail(const u32* owner, Stage stage);
phys_t allocateFallbackPage();
void clear(const u32* owner);
bool overrideWatermarks(u32 criticalBelow, u32 normalAbove, const u32* owner = nullptr);
void restoreWatermarks(const u32* owner = nullptr);
bool overridePoolWatermarks(u32 critLow, u32 normLow, u32 critHigh, u32 normHigh);
void restorePoolWatermarks();
}
#endif
#endif
