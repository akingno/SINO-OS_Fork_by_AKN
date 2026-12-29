# 10.2 B 候选调用者实施记录

10.2 B 的本轮历史交付随后发现遗漏，修正结果以 [B 复查记录](ext2-b-review.md) 为准（含宿主检查、命令边界和遗漏探针）。本记录只覆盖 B；默认切换、legacy/FAT12/旧 SDK 与临时入口删除属于 C，尚未开始。各报告保留自己的构建身份，分步通过不拼装成一次统一回归，也不将旧报告标成新源码。

## 已落地的迁移

- 启动：只读内存系统卷、运行时数据卷、缺盘/坏盘/只读回退；创建并提交 user；可信程序固定节点身份；逐页加载 SNX，路径快照 4096，参数页旧 executable 区清零。
- 正式调用者：conhost 委派目录能力，pvsh/gcmd 使用 File/Dir v2、u64、原始路径和显式 APPEND；cp 保活双方身份和目标观察，按实际短 I/O 续传，发布与持久化分别处理。
- 容量：行 1024、argv 3072、cwd/previous_cwd 4096、名称 255；历史在会话堆上；TerminalEditV2 为 1176 字节，拒绝旧短头。补全覆盖引号、转义、词中光标、/boot、跨页和超过 128 候选时完整共同前缀；失败保留输入。
- 旧探针：测试协调文件走显式授权与 v2，保留进程、完成记录、范围、作业、磁盘和 OOM 机制断言。宿主文件准备经测试专用 RunSession，不增加生产内核文件解释器。移除产品 sleep 后，其等待探针由专用测试工作进程承担；越权授予目录仍需被拒绝。
- 证据：宿主完整镜像哈希采用有界流式读取；Linux 正常检查同时要求退出码 0 且无 `? no`；候选快照解析真实 ext2。性能测试使用私有盘，禁止把旧构建标为当前来源。

## 分步证据

路径相对 `Build Output/dev/runs/`，详细断言、输入盘和停止后的输出盘位于报告引用的 VM 目录。

| 模块 | 报告 | 结果 |
| --- | --- | --- |
| 完整词补全、长名、容量/OOM/扫描失败 | vfs-client-zvZGcm/client-report.json | 3/3 |
| 启动矩阵 | regression-20261225-080349-495aa148/ext2-matrix-report.json | 7/7 |
| 退出/取消及资源归还 | regression-20261225-080349-495aa148/ext2-c-cleanup-report.json | 2/2 |
| 真实设备错误及安全前缀 | regression-20261225-080349-495aa148/ext2-c-io-report.json | 2/2 |
| 候选根、v2 文件探针、真实 Shell | regression-20261225-080747-0ea58218/ext2-candidate-report.json | 3/3 |
| 输出页/页表 OOM 与非可信同名副本 | regression-20261225-080747-0ea58218/ext2-c-memory-report.json | 2/2 |
| 文件及跨重启持久化 | regression-20261225-080747-0ea58218/regression-report.json | 6/6 |
| 21 MiB 冷重启与 Linux 完整比对 | regression-20261225-080747-0ea58218/ext2-cold-report.json | 2/2 |
| 显式只读策略、有/无 user | regression-20261225-081009-29bcdca2/ext2-matrix-readonly-report.json | 2/2 |
| 普通候选启动 | dev-20261225-080850-0c468949/boot-VWNrFO/boot-report.json | 1/1 |
| 普通控制台、输入、自动保存、退出/取消 | dev-20261225-081305-065957b4/console-HUrfwp/console-report.json | 9/9 |
| Shell 等待与会话委派 | regression-20261225-081953-2e4c8eb2/regression-report.json | 5/5 |
| 回收及前台作业存活 | regression-20261225-081953-2e4c8eb2/memory-reclaim-report.json | 9/9 |
| 磁盘等待、并发/冷启动、输出失效、通道所有权、无盘 | regression-20261225-081953-2e4c8eb2/disk-waits-report.json | 4/4 |

`regression-20261225-081953-2e4c8eb2` 与普通候选 `dev-20261225-082044-67b1a97d` 的源码身份为 `d212c1dd0ad447b7dbcb93ada679c8c5fae1ea578c55d676e854be486bea8084`。内核分别 258496/223776 字节；最大栈预算 6104/5540，均低于 6144 字节。

21 MiB 样本精确长度为 22020233 字节，冷启动导出 SHA256 为 `5dd5b0afac090718368234b2b5e7b6e0e7f79ed01db2784204c98bc84a98624c`。取消至提示符样本为 8 tick（100 Hz，约 80 ms）；不将该样本冒充 1280 MiB 取消测量。

## 最终补强的分步验收

以下各步分别使用自己的构建身份；没有重跑无关的已通过项。

| 模块 | 报告（相对 runs） | 结果 |
| --- | --- | --- |
| process/completion/cli/policy；坏映像真实加载回滚 | regression-20261225-092530-95e1c827/regression-report.json | 16/16 |
| 退出清理 | regression-20261225-092530-95e1c827/cleanup-report.json | 4/4 |
| 范围门禁 | regression-20261225-092530-95e1c827/ranges-report.json | 2/2 |
| PID 身份和文件协调 | regression-20261225-092530-95e1c827/pids-report.json | 8/8 |
| 作业/后台提交 | regression-20261225-092530-95e1c827/jobs-report.json | 5/5 |
| 完整词补全及无空格重定向 | vfs-client-c2Aa6O/client-report.json | 3/3 |
| OOM 等待及 EOF 协调 | regression-20261225-093012-01d41ad5/memory-waits-report.json | 13/13 |
| Shell 长名/补全/ENOSPC 旧目标保护、宽偏移追加 | regression-20261225-093012-01d41ad5/ext2-candidate-report.json | 3/3 |
| 增加非 ext2 盘的启动矩阵 | regression-20261225-093012-01d41ad5/ext2-matrix-report.json | 8/8 |
| 宽偏移/追加冷重启、21 MiB 完整比对及 fsck | regression-20261225-093012-01d41ad5/ext2-cold-report.json | 2/2 |

第一步原选测 48 项，memory-waits 在第 12 项遇到测试自身 EOF 竞争；保留失败报告。子进程先等待 EOF 事件再触发目标输出缓冲 OOM，未修改内核；第二步 29 项包含该专项重验。QEMU 首次本机串口连接被运行边界阻断，0 用例，随后相同构建以可连接本机端口的权限重试，未将基础设施失败记为通过。

候选 `093012` 的源身份为 `d4dad9d08a9ded4e58607c10c6c546ded34cc7f75146f6db08813f5b72a464fa`。冷重启后 Linux 使用 Debian 本地临时目录检查，再将完整证据复制回本轮目录，避免 DrvFS 小块 I/O 超时。1280 MiB 基线属于更早的 `081953` 快照，后续补强没有更改 cp 数据复制实现，未冒称在最终快照重复运行大文件基线。

## 测量和工具限制

QEMU IDE 拒绝以只读 raw 后端启动，所以只读 VM 使用内核明确的 readonly 挂载策略，核对完整磁盘哈希不变；不能称为真实设备写保护验收。Debian 安装了 e2fsprogs/ACL/attr，但没有 Python3 和完整 Perl 模块，快照导出改用只读 loop 挂载与 find/base64，不增加环境依赖。失败尝试与后续修复报告均保留。

1280 MiB 基线已完成，`regression-20261225-081953-2e4c8eb2/ext2-performance-complete-report.json` 为 3/3；原离线 DrvFS 超时报告保留。复制 2434.98 秒、0.525672 MiB/s；源/目标 SHA256 为 `5e79e4165b85164cd1ca3948f873fcd296c167eabc1e0ac3caa863e2bf2ec5b1`。冷启动与 Debian 本地工作目录的 fsck、cmp、完整哈希均通过，采样总页/低端页结束后恢复基线。旧探针和补全的最终补强已通过上表分步验收。设备读写/flush 为测试观察计数；元数据读取尚未单独拆分，堆峰值未独立插桩，总页数和低端池每秒采样。10.3 需要同环境进一步细分瓶颈，当前不作吞吐承诺。

## 最后核销与 C 的边界

调度存活 5/5：`regression-20261225-093705-9e3bbeaa/task-liveness-report.json`，源身份 `eaa30658061a42e41653d9759843923370d657d34e58ee443d1e2992ba94b054`。旧 2 tick 延迟在 ext2 的短提交下不能稳定与门禁重叠，`093552` 失败记录保留。候选先确认夹具写完，再注入 50 tick 设备等待；仍断言真实等待、精确 PID 的门禁、12 次取消和资源归还。大批写入的监控线程覆盖实际 FileWriteAtV2，而不是只围绕最后一次短提交；慢设备回收检查原写入进程仍存活。未改调度/回收内核来迎合探针。

容量/符号核对：候选产品仅 conhost/pvsh/gcmd；文件读写、目录枚举、stat/stage/publish/commit 使用 v2，宽偏移含追加和冷重启。仍出现的 OpenAt/RemoveAt/RenameAt 是未改版的通用请求布局，不能仅凭函数名认定 v1 遗漏。旧 FileIo/DirPage 执行代码仅默认构建分支或明确的拒绝测试；Test* 包装为测试夹具，不是生产兼容层。旧 IX 工具路由编号在候选映射到 gcmd，旧 SDK、产品源文件、legacy/FAT 分支和候选开关删除均明确留 C。

临时测试处置：保留 INDEX 已登记的候选启动/编辑/矩阵/冷重启/性能及 10.1 故障入口；C 将必要断言合入正式入口，再删除重复启动器和注入白名单。当前不自动加入 254 项稳定回归，不提前删除证据。128 GiB 是驱动可寻址边界，实测大卷为 4 GiB；未宣称完整 128 GiB 镜像验收。

最后默认普通构建 `dev-20261225-093840-7ddb6c43` 与上述候选存活构建源身份相同，ext2Candidate=false；`boot-RgiAEn/boot-report.json` 为 1/1。默认内核 220704 字节、最大栈 5548/6144；候选 ShellBridge 内核 258496 字节、最大栈 6104/6144。默认仍启动原流程，未执行 C。最终 diff 空白检查通过；计划、共同契约和测试目录已同步。
