# 同步与中断

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先读 [单核同步约定](../../Source%20Code/src32/sync/README.md)。IrqGuard 恢复进入前的 IF。写明持锁顺序、可否睡眠，以及唤醒与取消分别由谁负责。

## 阅读入口

相关文档按需查阅。[task-subsystem](../../Source%20Code/docs/task-subsystem.md)、[block-device](../../Source%20Code/docs/block-device.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/sync/irq.h`](../../Source%20Code/src32/sync/irq.h)
- [`src32/sync/irq.cpp`](../../Source%20Code/src32/sync/irq.cpp)
- [`src32/sync/mutex.cpp`](../../Source%20Code/src32/sync/mutex.cpp)
- [`src32/task/kernel_wait.cpp`](../../Source%20Code/src32/task/kernel_wait.cpp)
- [`src32/task/scheduler.cpp`](../../Source%20Code/src32/task/scheduler.cpp)
- [`src32/entry.asm`](../../Source%20Code/src32/entry.asm)

## 何时查看其他模块

调度或等待变化转 [进程、线程与调度](task.md)。磁盘 IRQ 转 [块设备、磁盘与选卷](storage.md)。卷锁转 [ext2 文件系统](ext2.md)。

## 开发约束与补充说明

内核 init、磁盘等待、睡眠锁和 ext2 卷锁验收见 tests/TESTING.md；稳定专项 test-disk-waits.js 接收本轮 ShellBridge 与普通目录，4 项。数据卷不可用时以系统卷的只读工作区继续启动；主循环处理 ShellBridge 控制包，普通命令由独占缓冲的内核线程执行。
