# ext2 双卷启动准备（10.2 B 已完成）

生产入口位于 `fs/ext2/startup.h/.cpp`：`prepare_startup` 与 `release_startup`。已接入开发候选构建的 init、filesys 授权、分段 SNX 加载器与 conhost/gsh/gcmd。默认构建仍执行现有流程；默认切换和删除属于 C。通过进程环境 `SINO_EXT2_CANDIDATE=1` 明确选择候选 BuildOnly，build.json 记录 ext2Candidate，ISO 使用同次固化的 system.ext2。本模块不是新的用户 ABI，也不是发行时可选的双文件系统模式。

调用者在线程上下文、发布任何命名空间消费者之前，提供 B0 的只读内存卷、实际 ATA inventory/Policy/Claims 与寿命覆盖启动后的 Startup 状态。只读系统卷直接注册并挂为根，不参加磁盘候选筛选；核对 `/boot`、`/home/user`、conhost/gsh/gcmd 三个必需程序节点。格式错误、缺少节点或已有根时失败并回滚，不能继续启动系统程序。

系统根建立后，复用运行时卷选择和 mount，把数据卷覆盖在 `/home`，不使用固定容量筛选。数据卷可写且没有 `/user` 时，以正式 VFS reserve/create/commit 创建并提交；readonly 但缺 user、缺盘、坏卷或候选歧义均退回系统盘上的空 `/home/user`，数据错误由 `Startup.data_status` 单独保留，调用者接入时必须打印诊断。readonly 数据卷已有 user 时保留该挂载并提供只读工作区。

回滚须先归还所有临时 PathRef/NodeRef，再撤销数据挂载、后端与 claim，最后撤销系统根。`release_startup` 只用于尚无消费者的启动回滚或隔离验收，遇到占用返回 Busy，不提供运行时卸载接口。所有内存设备、磁盘上下文和 Startup 的所有权由启动调用者保持。

临时专项 `tests/development/ext2-startup/test.js <本轮构建目录>`，以 `--list` 替换目录预览 4 项。使用本轮构建固化的镜像及哈希，覆盖正常创建、数据回退、只读与失败回滚；自动创建后的数据镜像经过 Debian e2fsck -fn 且无 `? no`。候选 init、加载器、filesys 目录来源及 conhost/gsh/gcmd 已进入下述真实 VM 分步验收；保留 SDK/探针与计划矩阵已按模块分步核销，证据见 [B 实施记录](ext2-b-implementation.md)。

## 候选调用者契约

系统卷使用 BOOT_SYSTEM_START_SECTOR/BOOT_SYSTEM_SECTORS 的只读 MemoryDevice 视图。启动固定只读系统目录和受信程序节点身份，加载时不凭同名、路径文本或可写副本授予控制台/探针权限。SYS_PROCESS_CREATE 先以 image_directory 的 LOOKUP|EXECUTE 权限解析原始路径，固定 NodeRef；4096 字节输入快照在堆上。SNX 每次至多读取一页，核对源 change/size，成功读取后再短暂 kmap 复制，不持映射跨 I/O，也不共享全文件 scratch。旧参数页 executable 槽清零。

gcmd 使用 File/Dir v2；cp 同时保留源和目标句柄，拒绝同一 mount_id/object_key，检查源版本，按实际读写数量推进 u64 偏移。目标已有文件用其句柄和 change 建 stage，缺失目标使用 EXPECT_ABSENT；发布之后由 Shell 做所在卷的 DirectoryCommitV2，成功返回提示符前确认持久化。追加使用 offset=0 的 APPEND 意图。当前命令表仅保留计划要求的命令，默认旧构建仍使用旧表。

候选编辑协议为 TerminalEditV2（1176 字节，size/version=2，text[1152]），旧 416 字节请求被拒绝。Shell 行最多 1023 字节，argv 最多 3072；历史 16 行位于会话匿名内存。cwd/previous_cwd 使用 4096 字节容量，原始路径先由 VFS 解析；提示符只缩略显示，不截断操作路径。内核规范行缓冲 1024，输入传输批次仍是 256；文本准备暂存分配于堆，不扩大内核栈帧。

SCS2 的格式校验仍在主循环；候选启动在独立内核线程执行，私有句柄表和请求快照贯穿加载。相同请求以 Again 重试领取一次结果；会话失效则取消并归还私有结果，不把可睡眠的 VFS 解析放入主循环。

验收入口：vm.js 3 项（真实启动、4 GiB 以上稀疏偏移、旧编辑短头拒绝、255 字节名称、超过 64 KiB 的 SNX 和 21 MiB 复制），linux.js 1 项（同次停止后的盘、fsck 无修复提示及完整字节比对）。各入口位于 tests/development/ext2-startup，必须使用精确的本轮候选构建目录。这些入口各自只证明对应范围；旧探针、OOM/取消组合和真实 1280 MiB 性能基线有独立通过记录，见 [B 实施记录](ext2-b-implementation.md)。


## B 收尾的候选验收与保留边界

测试协调文件由 `tests/guest/file_fixture.h` 使用显式目录授权和 File/Dir v2 创建、读取、发布与提交；该适配只用于探针。宿主准备文件由 `tests/support/candidate-command.js` 经受控 RunSession 启动测试夹具，生产命令覆盖仍通过真实 gsh/gcmd 会话。候选内核没有增加一套文件命令解释器。默认旧构建分支及旧 SDK 删除留在 C。

补全按光标所在完整词替换，支持未闭合引号、反斜杠转义、词中光标、工作区与 /boot 路由；候选超过 128 项仍扫描所有匹配计算共同前缀，并显示 more。OOM、扫描/行容量不足保持原行和 cwd；宿主 client 3 项覆盖失败边界，候选 VM 覆盖实际会话交接。

候选矩阵 `matrix.js` 为 8 项：缺盘、非 ext2、坏格式、不支持特性、非清洁、多个候选、创建 user、IDE3 分区卷。`matrix.js readonly` 为 2 项：已有 user 与缺 user。后者用显式 `SINO_EXT2_READONLY=1` 构建记录挂载策略，并核对全盘哈希不变；QEMU 的 IDE 后端不接受只读 raw 盘，所以不把该策略测试描述成物理只读设备测试。

`lifecycle.js cold` 为 2 项，复用本次 vm.js 已停止的私有盘，重新创建 VM，读取后用 Debian fsck 与完整文件比对验证。`lifecycle.js performance` 为 3 项，使用 1024 MiB RAM/1 vCPU、4 GiB ext2、4096 字节块、1280 MiB 非稀疏文件，实际 gsh cp、冷启动、Linux 完整 SHA256/字节比对。最长 90 分钟；失败不能降低文件大小冒称通过。环境、指标及报告见阶段实施记录。

复用 10.1 的 faults memory/cleanup 各 2 项、io 2 项时设置 `SINO_EXT2_TEST_CANDIDATE=1`，走正式候选系统根和数据卷。历史命名中的 C 指 10.1 C，不是开始 10.2 C。输出页/页表 OOM、同名非可信程序、退出/取消、设备安全前缀和资源恢复断言保留。临时入口继续登记，C 才提升必要覆盖并删除重复入口；本阶段不做默认切换、legacy/FAT/旧 ABI 删除。

B 复查补强已完成，见 [复查实施记录](ext2-b-review.md)。开发和发行启动前通过 check-data.ps1 检查非清洁数据盘，私有故障测试仅在显式恢复步骤调用；默认正常测试不自动修复。候选 conhost 显示数据挂载失败原因，避免把只读空回退误认为文件消失。
