# 系统调用与权限

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

Remote 变体的 ConsoleOp 104–107 仅限内核启动的控制台宿主。InstallCapacity 查询本次启动和数据卷容量，InstallChange 通过独占暂存句柄或已存版本提交经本机确认的变更。InstallRecord、InstallInstance 分别查询版本历史和活动进程。检查 task/process.cpp 的 workspace_frontend、filesys.cpp 的句柄引用和 vfs/installed.cpp 的封存检查。

从编号、分派、参数校验到 SDK 成对检查。对于退役编号，保留拒绝行为。

ABI 1 的 0x117–0x122 已退役。沿用 retiredCall，先于策略与参数检查返回 S_INVALID。保留能力掩码 0x02 和对象类型号 3。选 policy 2 项检查两种策略和相邻编号。

## 阅读入口

相关文档按需查阅。[os-interface](../../Source%20Code/docs/os-interface.md)、[identifier-lifetime](../../Source%20Code/docs/identifier-lifetime.md)、[file-objects](../../Source%20Code/docs/file-objects.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/api.h`](../../Source%20Code/src32/api.h)
- [`src32/task/process.cpp`](../../Source%20Code/src32/task/process.cpp)
- [`src32/object.cpp`](../../Source%20Code/src32/object.cpp)
- [`user/platform/include/sdk.h`](../../Source%20Code/user/platform/include/sdk.h)

## 何时查看其他模块

用户指针准备转 [内存管理](mm.md)。文件委派转 [VFS 与文件接口](vfs.md)。应用侧封装转 [用户 SDK 与应用构建](sdk.md)。

## 开发约束与补充说明

- Feature 掩码 268427247（26 个已实现机制，含 FEATURE_SYSTEM_SNAPSHOT=134217728、 FEATURE_STARTUP_VECTOR=67108864、 FEATURE_PROCESS_FS=33554432、 FEATURE_FOREGROUND_JOB=16777216，退役BOUNDED_RUN并新增PROCESS_CREATE，含 SYS_MPROTECT=0x15b、SYS_ANON_UNMAP_RANGE=0x15c、FEATURE_MPROTECT=1048576、FEATURE_MPROTECT_RANGE=2097152、FEATURE_ANON_UNMAP_RANGE=4194304），含 FEATURE_EVENT_WAIT=32768、FEATURE_THREAD_JOIN=65536、FEATURE_RECLAIM=131072、FEATURE_PROCESS_GROUP=262144、FEATURE_PURGEABLE=524288；SYS_EVENT_WAIT_BLOCK=0x151，THREAD_CREATE/JOIN/DETACH/EXIT_CODE=0x152..0x155，SYS_RECLAIM_SCORE=0x156，SYS_PROCESS_GROUP=0x157，ANON_PURGEABLE/LOCK/UNLOCK=0x158..0x15a。Event 专项 `node 'Source Code/tests/host/test-event-waits.js' '<ShellBridge 构建目录>'` 为 8 项（--list）。线程专项 `test-thread-waits.js <ShellBridge 构建目录>` 8 项（--list）；由 probe.xqtb 覆盖 v2 参数/帧、结果/栈回收、超时/输出失效、单消费者与拒绝外进程 TID、detach/复用及退出清理，按实际接口变化追加覆盖，详见模块指南。

- 严格策略（caps=0）默认拒绝，按白名单授权；兼容策略保留旧应用访问

- 管道读写、完成记录查询、终端字节读取、交互命令结果和手动复位 Event 支持显式线程级阻塞，超时为 0 表示无限等待，有限等待最多 60000 tick；Event 查询保留非阻塞，SDK 为 pavonis::event

句柄表由 object.h 的 HANDLES 与 object.cpp 的段管理控制，当前 255 个本地槽和 1024 个全局对象。提限前查 [编号寿命](../../Source%20Code/docs/identifier-lifetime.md)。FS_AT_CWD 永不签发，预留、撤销、等待和回收共用完整身份。按选测指南的 15.2 和编号寿命条目检查实际影响。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 系统调用与权限 | src32/api.h → src32/task/process.cpp:dispatchSyscall → src32/object.cpp；同步 user/platform/include/sdk.h | `regression.ps1 -Suite policy`；契约 docs/os-interface.md |

SYS_FILE_CONDITION=0x167，目录查询 16 字节 VolumeStamp，条件请求 32 字节。仅封装原文件操作，保留原授权，核对 policy 与 VFS 条件修改组合。
