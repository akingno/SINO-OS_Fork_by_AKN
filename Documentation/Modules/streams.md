# 管道与标准流

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先追踪谁持有读写端点，核对 EOF、取消和进程结束时关闭顺序。

## 阅读入口

相关文档按需查阅。[stream-pipes](../../Source%20Code/docs/stream-pipes.md)、[bounded-cli](../../Source%20Code/docs/bounded-cli.md)、[interactive-runs](../../Source%20Code/docs/interactive-runs.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/pipe.cpp`](../../Source%20Code/src32/pipe.cpp)
- [`src32/object.cpp`](../../Source%20Code/src32/object.cpp)
- [`src32/run_bridge.cpp`](../../Source%20Code/src32/run_bridge.cpp)
- [`src32/shell_bridge.cpp`](../../Source%20Code/src32/shell_bridge.cpp)
- [`src32/task/process.cpp`](../../Source%20Code/src32/task/process.cpp)
- [`user/platform/include/stream.h`](../../Source%20Code/user/platform/include/stream.h)
- [`user/platform/include/output.h`](../../Source%20Code/user/platform/include/output.h)

## 何时查看其他模块

改管道语法或委派转 [PavoShell 与命令工具](shell.md)。终端字节流转 [控制台、终端与键盘](terminal.md)。对象等待转 [进程、线程与调度](task.md)。

## 开发约束与补充说明

文件流重定向通过 Shell 打开并委派，`>` 原地截断，`>>` 追加，echo 与其他命令一致。user/platform/include/output.h 提供借用缓冲、短写续传和等待输入前刷新。展示内建可作为前台管道首段，写满 64 KiB 时撤销，不阻塞停放中的读端。契约见 Source Code/docs/user-shell.md。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 有限 CLI | src32/task/process.cpp:process_run_start、run_bridge.cpp、shell_bridge.cpp | `regression.ps1 -Suite cli` / `managed-cli`；run.ps1；契约 docs/bounded-cli.md |
| 管道与标准流 | src32/pipe.cpp/.h、object.cpp、task/process.cpp:ProcessCreateSpec；tests/guest/pipe_tests.cpp | `regression.ps1 -Suite pipes`；契约 docs/stream-pipes.md |
| 管道阻塞读写 | src32/task/process.cpp:transfer_pipe / waitCondition、src32/pipe.cpp:pipe_release | `tests/host/test-pipe-waits.js <ShellBridge 构建目录>`（9 项）；契约 docs/stream-pipes.md |
| 阻塞等待 SDK 与 Shell | user/platform/include/stream.h、user/platform/include/sdk.h、user/shell/pvsh.cpp:external | `tests/host/test-shell-waits.js <ShellBridge 构建目录>`（4 项，目录须含同次构建的 kernel-normal.exe）；契约 docs/os-interface.md |
