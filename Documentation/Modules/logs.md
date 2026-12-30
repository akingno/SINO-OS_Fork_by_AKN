# 日志与故障回溯

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

区分软件 panic 与 CPU 异常帧。保存原始输出，核对 Build ID、映像及符号摘要后再解析，不能跨版本套用地址。

## 阅读入口

相关文档按需查阅。[runtime-infrastructure](../../Source%20Code/docs/runtime-infrastructure.md)、[crash-reports](../../Source%20Code/docs/crash-reports.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/klog.cpp`](../../Source%20Code/src32/klog.cpp)
- [`src32/panic.cpp`](../../Source%20Code/src32/panic.cpp)
- [`src32/crash.h`](../../Source%20Code/src32/crash.h)
远程版使用 [IRQ4 收发程序](../../Source%20Code/src32/remote_uart.inc)。每次中断最多检查 8 轮，主循环也会处理挂起请求。回复等待发送时日志最多让出 5 个 tick，重试会续期。普通串口版不使用这个队列。

- [`src32/serial_log.cpp`](../../Source%20Code/src32/serial_log.cpp)
- [`user/commands/dmesg.h`](../../Source%20Code/user/commands/dmesg.h)
- [`tools/hardware/capture.js`](../../Source%20Code/tools/hardware/capture.js)
- [`tools/decode-crash.js`](../../Source%20Code/tools/decode-crash.js)

## 何时查看其他模块

改串口传输或操作实机转 [HP 真机操作](hp.md)。异常栈边界转 [进程、线程与调度](task.md)。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 日志 | src32/klog.cpp/.h | tests/host/test-src32-refactor.js --group diagnostics（4 项，先 --list） |
