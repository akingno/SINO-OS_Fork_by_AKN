# VFS 与文件接口

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先定位请求进入 VFS 的边界。路径解析与内容操作分开追踪，核对引用何时释放、权利从何取得。

## 阅读入口

相关文档按需查阅。[vfs-core](../../Source%20Code/docs/vfs-core.md)、[file-objects](../../Source%20Code/docs/file-objects.md)、[fs-client](../../Source%20Code/docs/fs-client.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/vfs/vfs.h`](../../Source%20Code/src32/vfs/vfs.h)
- [`src32/vfs/backend.h`](../../Source%20Code/src32/vfs/backend.h)
- [`src32/vfs/path.cpp`](../../Source%20Code/src32/vfs/path.cpp)
- [`src32/vfs/mount.cpp`](../../Source%20Code/src32/vfs/mount.cpp)
- [`src32/vfs/open_file.cpp`](../../Source%20Code/src32/vfs/open_file.cpp)
- [`src32/vfs/authority.cpp`](../../Source%20Code/src32/vfs/authority.cpp)
- [`src32/vfs/request.cpp`](../../Source%20Code/src32/vfs/request.cpp)
- [`src32/vfs/io.cpp`](../../Source%20Code/src32/vfs/io.cpp)
- [`src32/filesys.cpp`](../../Source%20Code/src32/filesys.cpp)
- [`user/platform/include/fs_client.h`](../../Source%20Code/user/platform/include/fs_client.h)

## 何时查看其他模块

后端契约改变转 [ext2 文件系统](ext2.md)。脏页或失效转 [文件页缓存](cache.md)。只改变命令展示转 [PavoShell 与命令工具](shell.md)。

## 开发约束与补充说明

- 开发镜像的 /installed 使用 src32/vfs/installed.cpp、catalog.inc 和 node.cpp。只读视图固定已封存的 P2 节点，写入、删除、重命名与 Stage 替换都要走节点变更检查。见 [执行来源](../../Source%20Code/docs/file-objects.md#installed-execution-view)。选 test-installed.js 5 项和 test-vfs.js concurrency 12 项。远程版的目录提交与恢复另选 test-boot.js --remote 的 versions 和 install-errors。
- 正式 VFS 为 ext2：活节点按需分配，16 个挂载，名称 255 字节、路径缓冲 4096（含 NUL）；长度/位置 u64，单次 I/O 64 KiB。Stage 替换 inode；目录提交要求 FS_COMMIT。旧 RAM 节点树、整文件 syscall、v1 结构/SDK 和 SINODSK1 快照已删除，旧编号拒绝。

- 新目录 v2 为 40 字节页头、24 字节记录头，名称/NUL/补零按 8 字节对齐，最长记录 280 字节。每页一次 `BackendOps.iterate`，由 `DirectorySink` 限制最多读取 64 KiB 目录数据；提交记录或跳过空槽的内部位置严格前进。页满、扫描额度不足或出错时先返回已验证的安全前缀。枚举无需逐项 stat/load，SDK 对 Again 最多自动重试两次。所有正式调用者只执行 v2。

- 文件 v2 的 Io/Stat/Stage/Commit 为 32/56/32/56 字节；位置、长度、分配量、身份、change/确认序号为 u64。读写先返回已确认字节数，零进展时才返回原错误；按返回值续传，追加仍使用 offset=0。allocated_bytes 来自后端，commit 成功必须给出非零后端序号。Stage 的重复确认和 Changed 保留历史结果，目录每次提交所在卷。新核心按参数大小先拒绝 v1，不新增兼容执行路径；Stat/Publish/Commit/DirectoryCommit 的整个头先准备为可读写，错误报告遵守 v2 契约。

VFS 路径只核对沿途目录移动版本，核心最多 8 次重查；挂载检查与目录移动/删除互斥。相关选测均见 TESTING.md。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 目录授权与文件对象 | src32/filesys.cpp、vfs/open_file.cpp、task/process.cpp:ProcessCreateSpec；tests/guest/file_tests.cpp | `regression.ps1 -Suite files`；契约 docs/file-objects.md |
| 新 VFS 睡眠并发 | src32/vfs/node.cpp、io.cpp、path.cpp、synchronization.h；契约 docs/vfs-core.md | `test-vfs.js concurrency` 12 项（先 --list）；与 reference/path/range/prepare/cleanup/dirabi/sdk/client 共 45 项。构建两种镜像核对栈预算；非睡眠卸载影响夹具时另 isolation 4、普通 boot 1，共 50；正式 syscall/uaccess 已由10.1 B接入，故障注入留到C |
| 新 VFS 节点、挂载与观察 | src32/vfs/vfs.h、backend.h、mount.cpp、node.cpp、observation.cpp | `node 'Source Code/tests/host/test-vfs.js' reference`，6 项，先 --list；新增编译单元做 BuildOnly，仅接入启动时加普通启动；契约 docs/vfs-core.md |
| 新 VFS 路径、固定挂载与目录修改检查 | src32/vfs/path.cpp、mount.cpp、BackendOps.parent | `node 'Source Code/tests/host/test-vfs.js' path`，4 项，先 --list；挂载/引用生命周期或后端操作表变化加 reference 6 项；构建及启动追加规则同上 |
| 新 VFS 范围与修改/发布 | src32/vfs/io.cpp、NodeReservation、Stage | `node 'Source Code/tests/host/test-vfs.js' range`，6 项，先 --list；后端/引用/观察变化加 reference 6，命名空间检查变化加 path 4；专项说明 tests/host/vfs/README.md |
| 新 VFS 目录授权与可信来源 | src32/vfs/authority.h/cpp、filesys_acquire_directory 的纯权利判定 | `node 'Source Code/tests/host/test-vfs.js' authority`，3 项，先 --list；现有授权接入变化加 files/policy 4，交互委派变化加 interactive 1；对象生命周期变化另按 TESTING 追加 |
| 新 VFS 请求准备与执行 | src32/vfs/request.h/cpp、PreparedRequest、RequestAdapter | `node 'Source Code/tests/host/test-vfs.js' prepare`，3 项，先 --list；新增单元做 BuildOnly；真实 Object/syscall/uaccess 接入才按 TESTING 追加；不把宿主故障注入当作页表 OOM 验收 |
| 新 VFS 打开状态与两段释放 | src32/vfs/open_file.h/cpp、close_open_file / release_open_file_step | `node 'Source Code/tests/host/test-vfs.js' cleanup`，3 项，先 --list；新增单元做 BuildOnly；只有实际原 Object/filesys/完成发布变化才追加系统清理/进程，按 TESTING 选测 |
| 新 VFS 回收 fence、Object 等待与工作线程 | src32/vfs/reclaim.h/cpp、OpenFile、object.cpp | `test-vfs.js reclaim` 5 项；引用迁移组合 47 项，工作线程/开机组合 38 项，见 TESTING.md。真实 Object 等待由 process 开机自检覆盖；该 5 项为通用回收基础；实际 ext2 磁盘回收由 test-ext2.js write/write-faults 覆盖 |
| 新 VFS 目录 v2 | src32/vfs/directory.h/cpp、BackendOps.iterate、user/platform/include/directory_v2.h、DirPageV2/DirEntryV2 | `node 'Source Code/tests/host/test-vfs.js' dirabi`，3 项，先 --list，含 i386 布局/SDK 编译；后端、请求、打开适配变化分别按 TESTING 加 reference/prepare/cleanup；不验证真实 ext2 |
| 新 VFS 文件 v2 与 SDK | src32/vfs/abi.h/cpp、BackendStat/CommitResult、user/platform/include/file_v2.h、sdk.h | `node 'Source Code/tests/host/test-vfs.js' sdk`，5 项，先 --list，含真实 SDK 的 i386 编译；元数据/范围/准备/路径变化按 TESTING 加 reference/range/prepare/path；不代替真实syscall/uaccess/磁盘集成 |
| 新 VFS 用户态路径/目录/补全助手 | user/platform/include/fs_client.h；契约 docs/fs-client.md | `node 'Source Code/tests/host/test-vfs.js' client`，3 项，先 --list；SDK/共享夹具变化加 sdk 5，目录格式变化加 dirabi 3；原始路径不先归一，完整匹配前缀及预算显式；普通Shell使用现行文件入口 |

15.5 条件写通过 io.cpp 的 begin_mutation 在卷锁内核对挂载和修改序号。任何新增可见写路径都要接入。参见 vfs-core.md 及 TESTING.md 条件修改组合。
