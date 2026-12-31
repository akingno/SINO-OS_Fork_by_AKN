# ext2 文件系统

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

只改文件内容先读写入顺序和对应写路径。区分发布、提交与 clean 状态，检查部分失败的返回。

## 阅读入口

相关文档按需查阅。[ext2-startup](../../Source%20Code/docs/ext2-startup.md)、[ext2-images](../../Source%20Code/docs/ext2-images.md)、[ext2-readonly](../../Source%20Code/docs/ext2-readonly.md)、[ext2-write-order](../../Source%20Code/docs/ext2-write-order.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/fs/ext2/startup.cpp`](../../Source%20Code/src32/fs/ext2/startup.cpp)
- [`src32/fs/ext2/ext2.cpp`](../../Source%20Code/src32/fs/ext2/ext2.cpp)
- [`src32/fs/ext2/mount.cpp`](../../Source%20Code/src32/fs/ext2/mount.cpp)
- [`src32/fs/ext2/write.cpp`](../../Source%20Code/src32/fs/ext2/write.cpp)
- [`src32/fs/ext2/write_file.cpp`](../../Source%20Code/src32/fs/ext2/write_file.cpp)
- [`src32/fs/ext2/write_directory.cpp`](../../Source%20Code/src32/fs/ext2/write_directory.cpp)
- [`src32/fs/ext2/write_reclaim.cpp`](../../Source%20Code/src32/fs/ext2/write_reclaim.cpp)
- [`tools/ext2-image.js`](../../Source%20Code/tools/ext2-image.js)

## 何时查看其他模块

设备范围或刷新行为转 [块设备、磁盘与选卷](storage.md)。发布和目录可见性转 [VFS 与文件接口](vfs.md)。系统镜像布局转 [引导、构建与发行](boot.md)。

## 开发约束与补充说明

- 所有修改命令在成功提示符前执行 DirectoryCommitV2；发布与持久化分别报告。没有手动 sync 命令；/boot 只读。非清洁盘由停止 VM 后的宿主 check-data.ps1 / Debian e2fsck 检查，失败阻止启动，不自动 -y。

10.2 C 当前入口：tests/host/ext2-system（各组先 --list，数量见 TESTING.md）；ext2qa、固定隔离夹具与 development/ext2* 已删除。ShellBridge 不提供内核文件 Shell，宿主文件准备由 fstest 显式 v2 夹具承担。11.5 已完成普通文件干净页缓存，写入与提交仍同步执行。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| ext2 系统卷 | src32/fs/ext2/startup.cpp、memory_device.cpp、boot-layout.h | 普通 boot 1；稳定 test-ext2.js image 8 |
| ext2 镜像与只读内存设备（B0） | tools/ext2-image.js、build-image32.js、src32/fs/memory_device.*、boot-layout.h；契约 docs/ext2-images.md | `node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'` 8 项，先 --list、先 BuildOnly；含实际系统文件/空盘/跨组读取和 Debian fsck；新增单元构建两种镜像，镜像构造变化加普通 boot 1；仅副产物，启动调用者在 B/C 切换 |
| 文件持久化 | src32/filesys.cpp → vfs/io.cpp → fs/ext2/write* → block_device.cpp | files 2 / persistence 4，真实双卷和冷启动 |
| 可写 ext2 后端（10.2 A） | src32/fs/ext2/write*.cpp、ext2.cpp、mount.cpp；契约 docs/ext2-write-order.md | 稳定 `test-ext2.js write` 19 项、`write-faults` 8 项、`write-order` 14 项，先 --list；含正式显式可写挂载、分配/文件/目录/属性/发布/回收、逐写故障及 WSL Debian fsck/往返。默认开机仍只读；不替代 B/C 的 Shell/PIO 集成。选测见 TESTING.md |

已安装程序的内容和选择目录分开提交，恢复时先校验记录再封存文件。参见 [VFS 契约](../../Source%20Code/docs/file-objects.md#installed-execution-view)。卷未正常卸载时维持原有工作区保护，禁用安装。
