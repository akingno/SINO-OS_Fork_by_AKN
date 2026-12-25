# 10.2 C 实施记录

状态：10.2 C 已完成并通过分步验收。10.3 未开始。基线 ae99f84（10.2 B）；不覆盖旧开发盘或用户数据，不把旧报告改记为新源码。

## 实现与逐符号核销

- 删除 `SINO_EXT2_CANDIDATE` 编译开关；普通和 ShellBridge 均从内存 ext2 系统卷启动，数据卷发现并挂载 /home。系统失败停机，数据失败保留原因并回退只读工作区。
- 删除 `storage.*`、`vfs/legacy.*`、`legacy_lock.h`、`boot_fat12.*`、`test_fixture.*`；删除全局 RAM 节点/页数组、SINODSK1 bank、legacy_snapshot、固定旧槽位准入和私有保护头。引用、目录授权、RequestAdapter、OpenFile、ReleaseFence 与回收工作线程保留。
- filesys 的对象内容统一为 OpenFile，删除 LegacyFileTag/旧 FileObject 分流、RAM staging 和旧执行器。旧 v1 结构只在拒绝测试的快照头中存在；生产按固定历史长度拒绝，不能执行旧请求。
- SYS_READ/WRITE/MKDIR/REMOVE/LIST/SYNC/MOVE 和既有 SYS_OPEN_PATH 保留编号并返回 S_INVALID；删除 homepath、旧 SDK 包装、Executable。SystemInfo.max_file 退役为零；参数页原 executable 区显式清零。SYS_WORKSPACE/DIR_GRANT/START_DIRECTORY 仍由 VFS 目录授权实现。
- 普通产品只打包 conhost/gsh/gcmd；删除 tview/writer。gcmd 只保留文件命令、echo、ps；gsh 继续负责编辑/补全/路径/自动提交。IX_READTOOLS/WRITETOOLS/BOOTTOOLS/BOOTCOPY 的 5–8 号退役，全部命令统一 IX_COMMAND，boot 读取经独立只读启动句柄。
- ShellBridge 删除 execute/command 中旧文件解释器、脚本/管道/重定向和 native ring-0 演示；仅保留传输、测试控制、进程启动/观察。真实产品命令覆盖由 gsh/gcmd 会话承担。
- SCS2 op8/rootRights、根目录工作线程/缓存删除；正常捕获启动工作线程交付统一命名空间与只读 boot 授权，不向用户程序恢复环境文件权限。旧 op8 返回 S_INVALID。
- ext2qa 独立程序及开发启动器删除；客体输出 OOM、设备错误前缀、取消/退出寿命并入 fstest/file_io_probe。可信来源仍比较不可变系统 inode，非可信同名副本不获得注入。线程拓扑检查使用只读 task_thread_inspection 元数据。
- 制镜器删除 FAT 表、目录与簇分配；BIOS 只保留加载所需固定扇区/几何字段，系统区直接写生成的 ext2。数据模板含 user 与预留 12 KiB lost+found。
- 开发/发行启动采用独立 data-ext2.img，保留旧 data.img。发行构建同时输出启动脚本、检查脚本与 empty-data.ext2；缺模板报错，不创建空白盘。镜像容量仅受扇区对齐与 LBA28 128 GiB 边界约束。
- 删除旧 test-volume 快照解析器，停止私有 VM 的旧空白 IDE0 占位；真实镜像映射/完整哈希继续核验。

## 测试处置

稳定注册表由 254 项调整为 108 项：core 99、stress 9，功能组仍 24。删除旧快照、退役产品工具和内核 Shell 业务期望；保留日志/语言/编辑模型、进程/内存/终端/网络机制。shell-commands 为真实 Shell 3 项，shell-transport 为控制协议 6 项。ext2 稳定宿主读/写/镜像专项数量不变。

`tests/host/ext2-system/` 持有必要的系统集成、故障矩阵、冷启动、恢复和性能入口；不再留活动 ext2 development 登记。固定隔离夹具的选卷/全盘不变由 matrix 承担，寿命/预算/无关线程进展由 cleanup 承担。历史 1280 MiB 基线保持 B 的构建身份；未改复制数据路径，不重复长拷贝或声称本轮测过 128 GiB。

## 已保存的分步证据

路径相对 Build Output/dev/runs。第一步源码 c85d57b022304aba76a2eece06678cff1ccca91465953b64ca5209c1f4eb3ad3：

| 检查 | 精确报告 | 结果 |
| --- | --- | --- |
| v2 SDK | vfs-sdk-rhC40N/sdk-report.json | 5/5 |
| OpenFile 清理 | vfs-cleanup-sSQMg1/cleanup-report.json | 3/3 |
| 镜像及 Debian fsck | ext2-image-v1Mhyn/report.json | 8/8 |
| 普通启动 | dev-20261225-145231-63a58dd9/boot-0COJeS/boot-report.json | 1/1 |

第一步真实 Shell 在填盘夹具处失败：B 复查扩大输出缓冲至 96 KiB，却连带使单次填盘写入超过 64 KiB。改夹具固定分块，未放宽内核。第二步合并 fstest 后子进程参数分流错误已修复。失败构建与报告保留，后续证据追加于此。

第二步已通过的报告：vfs-selection-UhelYF/selection-report.json 4、vm-config-1NB7vv/vm-config-report.json 4；注册表 12、摘要选择 4（宿主输出）。regression-20261225-150228-ff7fd680 的 transport 6、shell-commands 3、files 2、persistence 4 通过，整体因旧 policy help 期望失败；未把整体记成通过。dev-20261225-150350-11173fde/boot-gy3zY8/boot-report.json 1/1。

第三步：regression-20261225-150915-7d3d3551 的 policy 2、interactive 1 通过；process 客体通过但 WSL loop 卸载偶发忙导致宿主取证失败，整体保留 FAIL。取证增加最多 5 秒的卸载等待，超时仍失败，不跳过 fsck 或修复磁盘。

源码 af3570cd8e5a579565aaf7f153e2396cf71354570a832552eda16b73877e7b8e：
- regression-20261225-151135-e32e8747/regression-report.json：process 8、managed-cli 12，全组 20/20。
- 同目录 ext2-c-memory-report.json、ext2-c-cleanup-report.json、ext2-c-io-report.json：各 2/2；ext2-matrix-report.json 8/8；ext2-candidate-report.json 3/3；ext2-candidate-linux-report.json 1/1。
- dev-20261225-151404-ec98d850/console-eo1Y5p/console-report.json：普通控制台 9/9。两种内核最大栈 5028/6144 字节。

末步删除宿主测试中残余旧构建分支、过时启动参数及无人使用的文本工具头；宿主夹具改名 file-fixture-command，移除注册表循环依赖。最终构建证据如下。

末步业务构建 regression-20261225-151813-f801f508（源码 2d9f7616590bddccb21b390868836ba0f1d2d440c6b2f04b629944feb1cc960e）：regression-report.json 的 files 2、persistence 4、shell-commands 3 共 9/9；ext2-candidate-linux-report.json 1/1。Linux 检查使用统一回归保留的同次私有盘，核对 e2fsck 输出无 `? no`、21 MiB+137 完整复制数据及 /boot 文本。

随后仅清理两处空白、调度控制台的旧盘分支，并将磁盘等待的旧日志断言换成实际 DISK A DONE 顺序断言。生产行为未再改变；新源码身份重新构建后用于剩余普通启动/控制台/磁盘等待验收，不将上面的报告改写成新身份。git diff --check 通过。

剩余专项使用源码 184a2bb55fbbe5d5983a9dafe32fa85aa944196c40a8c005d13e324e5372521a：ShellBridge regression-20261225-152224-5b151c12，普通 dev-20261225-152309-663d6e58。与前一业务构建相比，boot-manifest 全部产品/探针文件完全一致。
- dev-20261225-152309-663d6e58/boot-zwXGNd/boot-report.json：1/1。
- regression-20261225-152224-5b151c12/disk-waits-report.json：4/4，包括真实并发写入/冷恢复、取消/输出重新校验、无盘只读控制台和控制帧所有权。

最终普通构建 dev-20261225-152309-663d6e58 的其余证据：
- console-68FnPV/console-report.json：控制台 9/9。
- console-t0LZDP/console-report.json：审计 5/5。
- console-N85fgX/console-report.json：命令 OOM 1/1。
- console-FLSeQQ/console-report.json：大 Shell OOM 1/1。
- scheduler-console-hWD3HL/scheduler-console-report.json：调度响应 1/1。

末步共 44 项：注册表 12、文件/持久化/真实 Shell 9、Linux 1、普通启动 1、控制台 9、审计/OOM 7、调度控制台 1、磁盘等待 4。均按模块预览、精确报告摘要核验；各专项不超过 20 项。之前失败的报告保留，并记录修正原因，没有覆盖为成功。

## 完成范围

C 默认切换、逐符号删除、稳定测试接管、开发/发行数据模板与文档均完成。没有新增符号链接支持、Unix 身份权限或开机修复器；没有启动 10.3。后端读写/顺序实现及复制循环未在 C 优化，沿用 A/B 已验收契约和 B 的 1280 MiB 基线。本轮实际复制为 21 MiB+137 并做 Linux 完整字节核对，不宣称测试过 128 GiB。旧开发/发行 data.img 未改写；所有验收使用私有盘。
