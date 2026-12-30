# 技术文档索引

[用户态平台边界](user-platform.md)列出独立应用、系统程序和测试构建使用的头文件、运行库与服务权限。

本文按当前契约分类。源码和 ABI 的变动同步修改对应文档；历史构建结果不是当前验收证据，逐阶段计划与交接记录不放在这里。

| 类别 | 文档 | 内容 |
| --- | --- | --- |
| 用户配置 | [config-files.md](config-files.md) | .conf v1 语法、Shell 配色、刷新和应用隔离 |
| 总览与开发 | [architecture.md](architecture.md) | 架构、模块与硬边界 |
| 总览与开发 | [app-dev-guide.md](app-dev-guide.md) | Ring 3 应用构建、SDK 与入口 |
| 构建与验证 | [读性能测量](read-performance.md) | 页缓存、CLI 并发与终端计时口径 |
| 构建与验证 | [testing.md](testing.md) | 环境、构建、执行和读取结果 |
| 构建与验证 | [模块选测指南](../tests/TESTING.md) | 日常修改应选择哪些测试 |
| 构建与验证 | [test-catalog.md](test-catalog.md) | 系统、宿主、框架、探针和辅助文件分类 |
| 引导与运行时 | [boot-image.md](boot-image.md) | BIOS/ext2 系统镜像和 MBR 硬盘布局 |
| 引导与运行时 | [HP Compaq 6730b](../../Documentation/HP-Compaq-6730b.md) | 参考机硬件、BIOS 设置、双向串口实测与适配边界 |
| 引导与运行时 | [runtime-infrastructure.md](runtime-infrastructure.md) | 日志 |
| 内核与 ABI | [crash-reports.md](crash-reports.md) | 崩溃报告、dmesg、宿主地址翻译 |
| 内核与 ABI | [os-interface.md](os-interface.md) | 系统调用、能力、等待、线程和匿名内存 |
| 内核与 ABI | [mm-access.md](mm-access.md) | 内存所有权、配额、维护事务和用户复制 |
| 内核与 ABI | [task-subsystem.md](task-subsystem.md) | 调度、清理、内核栈及同步边界 |
| 内核与 ABI | [identifier-lifetime.md](identifier-lifetime.md) | PID/TID/Object/Handle 编码与寿命 |
| 文件与 IPC | [file-objects.md](file-objects.md) | 目录授权、文件对象、发布与提交 |
| 文件与 IPC | [vfs-core.md](vfs-core.md) | 新 VFS 引用、路径、授权、请求准备/执行、范围 I/O、文件/目录 v2 与 SDK、修改/发布、打开状态与预算清理 |
| 文件与 IPC | [block-device.md](block-device.md) | 有界卷视图、LBA28/48 与字节范围、对齐/只读与部分传输/刷新错误、同步循环上界 |
| 文件与 IPC | [volume-selection.md](volume-selection.md) | MBR/裸卷发现、只读probe与UUID选择、区间归属、旧IDE0准入和宿主磁盘映射 |
| 文件与 IPC | [volume-isolation.md](volume-isolation.md) | 私有多盘VM、完整镜像校验、受控夹具寿命和构建身份，启用限制 |
| 文件与 IPC | [ext2-write-order.md](ext2-write-order.md) | 10.2 A 写后端、具体写入/刷新边界、状态、容量、flags、属性与磁盘回收 |
| 文件与 IPC | [ext2-readonly.md](ext2-readonly.md) | 只读 ext2 格式、开机挂载、资源观察与真实 Linux 镜像验收 |
| 文件与 IPC | [ext2-images.md](ext2-images.md) | Windows 原生 ext2 镜像生成、系统盘布局与只读内存设备 |
| 文件与 IPC | [ext2-startup.md](ext2-startup.md) | B 候选双卷 init、加载器、Shell、工作区回退与验收边界 |
| 文件与 IPC | [fs-client.md](fs-client.md) | 工作区路径/目录/补全助手、原名与显示分离、Shell 调用点及容量的成组迁移 |
| 文件与 IPC | [bounded-cli.md](bounded-cli.md) | 宿主 CLI、实时管道与运行协议 |
| 文件与 IPC | [stream-pipes.md](stream-pipes.md) | 管道端点、标准流和阻塞传输 |
| 应用开发 | [terminal-sdk.md](terminal-sdk.md) | 前台应用绘制、按键与批量输出 |
| 文件与 IPC | [terminal-sessions.md](terminal-sessions.md) | 文本会话、前后台及等待 |
| 文件与 IPC | [interactive-runs.md](interactive-runs.md) | Shell 直接创建前台作业与启动时序图 |
| 控制台与应用 | [editor.md](editor.md) | edit 编辑、查找、保存和冲突处理 |
| 控制台与应用 | [framebuffer.md](framebuffer.md) | VBE 模式、显存、字体和救援启动 |
| 控制台与应用 | [text-console.md](text-console.md) | 开机文字控制台和自动保存验收 |
| 控制台与应用 | [user-shell.md](user-shell.md) | Shell 解析、路径与命令结果 |
| 控制台与应用 | [floating-point.md](floating-point.md) | x87 线程状态、小数读写、数学函数和 calc |
| 控制台与应用 | [shell-tools.md](shell-tools.md) | 命令发现、只读工具和日历查询 |
| 控制台与应用 | [file-tools.md](file-tools.md) | 文本显示、分页与文件一致性 |
| 控制台与应用 | [workspace-shell.md](workspace-shell.md) | 工作区写入、目录提交和持久化 |
| 控制台与应用 | [shell-editing.md](shell-editing.md) | 行编辑、补全和重绘协议 |

选测指南、测试目录和构建操作说明各保留一个入口；具体覆盖、用例数量集中在测试目录，其他契约文档只保留相关验证入口。

- [进程创建、管理与记账](process-management.md)：创建规格、授权、会话和查询。

- [前台作业与输入模式](job-control.md)：整组完成、终端流委派与Ctrl+C。

10.2 B 分步报告与测量记录见 [ext2-b-implementation.md](ext2-b-implementation.md)。

10.2 B 宿主检查与调用者审计修正见 [ext2-b-review.md](ext2-b-review.md)。

- [10.2 C 实施与核销](ext2-c-implementation.md)：唯一 ext2 路径、退役入口及分步证据。
