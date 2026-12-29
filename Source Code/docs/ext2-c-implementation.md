# 10.2 C 实施记录

状态：10.2 C 已完成并通过分步验收。10.3 未开始。基线 ae99f84（10.2 B）；不覆盖旧开发盘或用户数据，不把旧报告改记为新源码。

## 实现与逐符号核销

- 删除 `PAVONIS_EXT2_CANDIDATE` 编译开关；普通和 ShellBridge 均从内存 ext2 系统卷启动，数据卷发现并挂载 /home。系统失败停机，数据失败保留原因并回退只读工作区。
- 删除 `storage.*`、`vfs/legacy.*`、`legacy_lock.h`、`boot_fat12.*`、`test_fixture.*`；删除全局 RAM 节点/页数组、SINODSK1 bank、legacy_snapshot、固定旧槽位准入和私有保护头。引用、目录授权、RequestAdapter、OpenFile、ReleaseFence 与回收工作线程保留。
- filesys 的对象内容统一为 OpenFile，删除 LegacyFileTag/旧 FileObject 分流、RAM staging 和旧执行器。旧 v1 结构只在拒绝测试的快照头中存在；生产按固定历史长度拒绝，不能执行旧请求。
- SYS_READ/WRITE/MKDIR/REMOVE/LIST/SYNC/MOVE 和既有 SYS_OPEN_PATH 保留编号并返回 S_INVALID；删除 homepath、旧 SDK 包装、Executable。SystemInfo.max_file 退役为零；参数页原 executable 区显式清零。SYS_WORKSPACE/DIR_GRANT/START_DIRECTORY 仍由 VFS 目录授权实现。
- 普通产品只打包 conhost/pvsh/gcmd；删除 tview/writer。gcmd 只保留文件命令、echo、ps；pvsh 继续负责编辑/补全/路径/自动提交。IX_READTOOLS/WRITETOOLS/BOOTTOOLS/BOOTCOPY 的 5–8 号退役，全部命令统一 IX_COMMAND，boot 读取经独立只读启动句柄。
- ShellBridge 删除 execute/command 中旧文件解释器、脚本/管道/重定向和 native ring-0 演示；仅保留传输、测试控制、进程启动/观察。真实产品命令覆盖由 pvsh/gcmd 会话承担。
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


## C 审查修正（基线 296ab91，2026-12-25）

按 writeext2.md 的 C 修正清单核对，第 1–24 条均采纳；本轮不进入 10.3。原有未提交的文档更新保留。审计原文和上述历史报告不改写为本轮证据。

- 1–3：发行启动实际接入 data-ext2.img；嵌套调用的 WSL stdin 使用无 BOM UTF-8，无法用于 drvfs 的逗号/分号路径明确报错。新增真实发行脚本的两项私有测试，覆盖旧 data.img 保留、QMP 实际映射、中文目录修复和可写屏幕。HeadlessTest/QmpPort 仅便于无窗口、独立端口验收；普通启动仍显示窗口。
- 4–10：删除失效语言测试、补行编辑宿主编译选项；压力基线核对完整资源归还；独立工具查找/复制 empty-data.ext2；内存测试不再依赖控制通道的分号和 echo；启动后端宿主编译隔离内核 include；disk_test 读取首块存在的盘；目录 ABI 拒绝测试使用历史线格式快照。第 7 条改成两次独立缺页进程启动，并明确断言不声称它们同时等待。
- 11–14：增加子程序目录权限不放大、无授权不自动获得工作区、挂载引用回归基线和只读回退屏幕断言。
- 15：四处固定 Yield(50) 改为真实 READY/放行握手。只有 ShellBridge 中匹配不可变程序身份与精确模式的探针启用；宿主设置延迟后发送 probe-continue。等待有绝对期限，终止解栈后清除所有者，不改变普通镜像 ABI 或设备调度。
- 16–19：更新镜像内文本、发行说明、入口和契约文档，清除现行描述中的 FAT/RAM 快照、退役工具、旧控制命令及语言表要求。新增发行专项登记在 AGENTS、TESTING 和 test-catalog。
- 20–23：删除死 Shell 分支及缓存、未使用的 ext2 initialize/boot、uaccess_resident、hello.asm、空宏块、旧数据盘变量、FAT 宿主回退、DEMO.SH 和 basic 头。
- 24：按用户决定删除语言表、翻译资源、生成器和 SDK 包装；SYS_UI_LANGUAGE 保留编号，两种策略均返回 S_INVALID，policy 覆盖。构建不再需要 Python。稳定注册表现为 24 组/96 项（core 87、stress 9），infrastructure 8、diagnostics 4。上述 108 项是 C 初次完成时的历史数量。

### 本轮构建与分步证据

测试源码身份：10987efa4971339e9b708809ead719e782169b55bfe64f1e75e344e0daed6ff8。
普通构建 N=`dev-20261225-193256-2d6f91e8`；ShellBridge B=`regression-20261225-193220-441a7c5e`。下列路径相对 Build Output/dev/runs，N/B 为这两个精确目录。两种内核栈检查通过，最大 5028/6144 字节。

| 步骤 | 精确证据 | 已验收 |
| --- | --- | --- |
| 1：发行/宿主/启动/控制台 | N/release-D36QRB/release-report.json；vm-config-31wEhm/vm-config-report.json；ext2-host-check-YIB4Bu/report.json；B/ext2-recovery-report.json；N/boot-jarPlD/boot-report.json；N/console-kt5knK/console-report.json；N/console-sLpBcP/console-report.json | 26/26 |
| 2：迁移入口与语言退役 | B/regression-report.json 中 infrastructure 8 项 PASS；regression-check-6hGjfL/regression-report.json 压力9项；ext2-startup-KscxXu/report.json；B/ext2-b-commit-failure-report.json；vfs-dirabi-cNiSVG/dirabi-report.json；B/disk-waits-report.json；Build Output/c-review-plan.log 的12项宿主检查 | 41/41 |
| 3：内存入口 | B/memory-{images,anonymous,vma,purgeable,reclaim}-report.json，各7/7/2/5/9项 | 30/30 |
| 4：六个独立入口 | regression-check-{7GwFUX,mmYKAs,QyLBAX,7L0vd6}/regression-report.json，各6/9/4/11项；cli-20261225-193700-b32866e9/cli-report.json；shell-20261225-193738-1eddb054/shell-report.json | 32/32 |
| 5：授权/引用/握手 | regression-check-CBPNzz/regression-report.json 19项；B/{jobs,task-liveness,ext2-c-memory,ext2-c-cleanup,ext2-c-io}-report.json，各5/5/2/2/2项 | 35/35 |
| 6：共用资源基线 | B/{event-waits,thread-waits,pids,memory-waits,cleanup,kernel-sleep,maintenance,ranges}-report.json，各8/8/8/13/4/3/4/2项 | 50/50 |
| 7：其他引用调用者 | regression-check-P8nh7c/regression-report.json 15项；B/process-management-report.json 9项；B/process-create-report.json 4项；B/scheduling-report.json、B/memory-performance-report.json 各2项 | 32/32 |

第一步的 VM 配置与 host-check 报告使用先前源码 2a9a9bf23515077b34220285c04c2f8e5bdf0c3ec8465c9edf2e852e57264cc0；之后只修正新探针握手和新发行测试的输出句柄，不影响这两项检查对象。CLI 报告没有 cases 数组，通用摘要工具不能解析；原 cli-report.json 明确记录 PASS、reason=1、code=0、incomplete=false、VM 已停止，作为该独立入口的证据，不改写原报告。

失败记录保留：首轮 WSL/Get-CimInstance、本机串口 TCP 被沙箱拒绝；获准访问后仅重跑相应失败项。B/regression-report.json 整体仍为 FAIL，因为同轮 process-stress 未启动，但 infrastructure 的8项均通过；压力9项重跑报告单列，不宣称原整体通过。初次 ShellBridge 编译发现新增握手误用内核没有的 memcmp，改为有界字节比较，并修正等待期限退出检查。发行测试初次因子进程继承输出管道挂起，已停止该私有进程，改为文件句柄与相对 VGA 导出路径后两项通过。

私有破坏验证5/5通过，汇总位于 Build Output/c-review-mutations/report.json：权限放大、自动补目录、漏还程序引用、忽略readonly状态和错误readonly文字均按目标原因失败，私有副本源码最终恢复。正式工作区未引入故障。1280 MiB 复制基线沿用 B，本轮未重跑，不宣称测试过128 GiB。10.3 未开始。

上述7步共246项通过，另5处私有破坏验证通过。最终静态检查发现删除语言资源后 resources 空目录不会保留在干净克隆中，已从源码指纹遍历移除；实际删除空目录后再次构建两种镜像。另删除 uaccess_resident 遗留注释并更新测试入口状态文字。这三处收尾不改变运行逻辑，历史测试报告保持原身份；最终构建与启动证据见下方追加。

最终收尾源码身份 `9fb4a6e13f56af6b180a1cfe86965d43b43012ba1ede325ac55709668f1f6d3b`：ShellBridge `regression-20261225-194540-1d913c68`、普通 `dev-20261225-194616-cc82bfcc` 均构建成功，构建时 resources 目录确实不存在；普通 `dev-20261225-194616-cc82bfcc/boot-V233fz/boot-report.json` 为额外启动1/1。最终 git diff --check 通过。所有24条已核销，没有延期项；第7条的并发语义限制和 CLI 摘要格式限制已在上文明确。未进入10.3。


## 10.1/10.2 测试有限去重（2026-12-25）

范围仅为用户批准的4项重复覆盖，以及 reclaim-failure 独有断言迁移后的原用例删除。不修改生产源码，不合并其他入口，不开始10.3。此前报告的用例数量和源码身份保持历史原值；以下记录当前数量和本轮新证据。

步骤1：删除 ext2-system/editor.js 的3项重复运行，line-edit/line-model/terminal-model 留在 infrastructure；删除 vm.js 的 ext2.candidate.files，完整 fstest suite 及冷启动仍由 files/files-reboot 验证。保留 root/大偏移和真实Shell用例，shell-commands 由3项变2项。稳定注册表现为24组/95项，core86、stress9；Linux报告接收端及注册表断言同步更新。验收25/25通过：regression-20261225-195210-ec54304a/regression-report.json 的 infrastructure8、files2、shell-commands2；同目录 ext2-candidate-linux-report.json 1项；Build Output/ext2-dedupe-plan.log 的注册表12项。构建/测试源码身份20f1b69dba8be90f6850b51a3a884bdc30e956560db3e30bcceef9d976252f6b。

步骤2：将回收开始时的 pending==1，以及失败后 fence 完成、I/O错误和 repair_records 保留断言集中到 write-faults/reclaim-boundaries，再删除 write 中原 reclaim-failure；write 由20项变19项，write-faults8和write-order14保持不变。

第二步27/27通过：ext2-write-backend-FlZe0E/backend-report.json 19项、ext2-write-faults-Ov27hd/faults-report.json 8项，路径相对 Build Output/dev/runs；两份报告源码身份均为 ac67e056ac5e7b76e0d072d9f308e2e28803d2044ebe2a23a9df0aa6e8fcebd0。包含 Linux 正常镜像检查、双向往返及迁移后的回收故障断言。先预览，再按精确报告读取摘要；不重跑无变更的write-order14，不复用第一步旧源码身份的VM。

本轮两步合计52项通过，各步25/27项、每个专项至多19项。最终检查无活动的 editor 或 ext2.candidate.files 注册/入口引用，无原 reclaim_faults 函数或 reclaim-failure 注册项；保留历史报告中的旧名称和数量。git diff --check 通过。仅完成批准的5项去重，没有其他合并，10.3未开始。
