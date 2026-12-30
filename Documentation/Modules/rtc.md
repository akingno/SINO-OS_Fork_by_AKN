# 时钟与时间

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

区分 RTC 墙钟、累计 tick 和宿主接收时间。仅修改日期格式时从 gcmd.cpp 开始。

## 阅读入口

相关文档按需查阅。[runtime-infrastructure](../../Source%20Code/docs/runtime-infrastructure.md)、[os-interface](../../Source%20Code/docs/os-interface.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/rtc.cpp`](../../Source%20Code/src32/rtc.cpp)
- [`src32/kernel.cpp`](../../Source%20Code/src32/kernel.cpp)
- [`src32/task/process.cpp`](../../Source%20Code/src32/task/process.cpp)
- [`user/commands/gcmd.cpp`](../../Source%20Code/user/commands/gcmd.cpp)

## 何时查看其他模块

时钟中断和调度期限改动转 [进程、线程与调度](task.md)。实测偏差采集转 [HP 真机操作](hp.md)。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 时钟与 RTC | src32/rtc.cpp、src32/task/process.cpp:SYS_TIME | `regression.ps1 -Suite rtc-driver` |

15.5 格式、月历与整秒等待见 user/commands/daily.h，time 使用系统快照计时。选测见 TESTING.md 日用工具组合。
