# 文件页缓存

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

从缓存键、页引用与失效条件开始。只改命中路径时，沿调用者查看对应读取入口。

## 阅读入口

相关文档按需查阅。[mm-access](../../Source%20Code/docs/mm-access.md)、[vfs-core](../../Source%20Code/docs/vfs-core.md)、[ext2-write-order](../../Source%20Code/docs/ext2-write-order.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/mm/page_cache.cpp`](../../Source%20Code/src32/mm/page_cache.cpp)
- [`src32/mm/page_cache.h`](../../Source%20Code/src32/mm/page_cache.h)
- [`src32/vfs/cached_read.cpp`](../../Source%20Code/src32/vfs/cached_read.cpp)
- [`src32/vfs/io.cpp`](../../Source%20Code/src32/vfs/io.cpp)
- [`src32/task/reclaim.cpp`](../../Source%20Code/src32/task/reclaim.cpp)

## 何时查看其他模块

物理页释放转 [内存管理](mm.md)。写入、截断和发布转 [VFS 与文件接口](vfs.md)。修改落盘顺序转 [ext2 文件系统](ext2.md)。回收预算与唤醒转 [进程、线程与调度](task.md)。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 可写文件缓存 | src32/vfs/io.cpp、mount.cpp、fs/ext2/mount.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/writable.js' <ShellBridge 目录>` 7 项，先 --list，组合 39 项见 TESTING.md |
| 部分读取与热点保留 | src32/vfs/read_benchmark.inc | tests/host/mm/page-cache/read-patterns.js 先 --list，再传 ShellBridge 构建目录，3 项。[测量和摘要](../../Source%20Code/docs/read-performance.md) |
| 大文件顺序读取测量 | src32/vfs/read_benchmark.inc | 按需 `node 'Source Code/tests/host/mm/page-cache/large-read.js' <ShellBridge 目录>` 1 项，先 --list |
| 文件缓存回收 | src32/mm/page_cache.cpp、task/scheduler.cpp、process.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/pressure.js' <ShellBridge 目录>` 6 项，先 --list，组合 43 项见 TESTING.md |
| 文件页缓存基础 | src32/mm/page_cache.h/.cpp、page.cpp:tryCacheFrame | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/test.js' <ShellBridge 目录>` 6 项，先 --list，页归属组合 34 项见 TESTING.md |
| 不可变系统卷缓存 | src32/vfs/cached_read.cpp、node.cpp、fs/ext2/startup.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/system.js' <ShellBridge 目录>` 5 项，先 --list，组合 42 项见 TESTING.md |
