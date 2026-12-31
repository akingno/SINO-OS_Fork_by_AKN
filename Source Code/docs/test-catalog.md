> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# 当前测试目录

日常按 [模块选测指南](../tests/TESTING.md) 选择命令；本文是完整目录，无需每次通读。临时开发项独立登记在 [development/INDEX.md](../tests/development/INDEX.md)，不计入下面稳定回归。

统一入口登记 **23 个功能组、94 个固定用例 ID**：`core` 22 组/85 项，`stress` 1 组/9 项。此数不包括下面独立列出的启动、内存、测试器单元检查和原有系统专项。组合按固定 ID 去重，重复入口不产生新覆盖；内部断言、夹具、兼容转发和辅助文件不额外计数。

## 14.12 B 的用例迁移

| 原入口 | 去向 |
| --- | --- |
| `network.loopback-network-runs-in-ring-3-and-releases-its-handles` | 随回环协议、专用启动授权和来宾测试一起删除。通用对象和句柄回收仍由 process 的启动、用户态和故障用例验证。 |
| `policy.legacy-versioned-queries-preserve-compatibility`、`policy.strict-policy-denies-every-ambient-entry` | 在两种策略下逐一检查 0x117–0x122 返回 S_INVALID，启动能力不含 0x02。保留相邻号、其他能力值及活动调用的权限断言。 |
| `process.headless-ring-3-abi-permissions-threads-handles-and-binary-vfs` | 将默认拒绝断言改为退役号段两端的检查。 |
| `memory.wait.earlier-buffer-unmapped` | 删除仅用于收包的 wait-buffers-net 子模式。保留目录和进程创建的两缓冲区重验、进程故障及资源基线检查。 |
| `memory.wait.unmapped-buffer-releases-reservations` | 在读请求等待内存时写入字节，再解除目标映射。请求失败后仍能读回同一字节，覆盖原本由数据报检查的失败不消费输入语义。 |

其他固定 ID 保持原样。旧报告按其构建版本留档。

## XQTB 宿主专项

`tests/host/test-xqtb.js`（先 `--list`）使用独立输出目录和 Debian 工具链。5 项格式检查覆盖身份、程序头、Note、段布局和保护页边界。5 项构建检查覆盖段与栈探测、符号及装载范围、重复构建及五目标隔离对照、失败清理和应用发现。报告为本轮 xqtb-report.json。

## 崩溃与日志独立专项

- test-crash.js 6 项，检查用户故障类型、地址、保护区、回溯与符号翻译。
- test-dmesg.js 2 项，检查真实 Shell、状态码、日志查询和缓冲绕回。内核双重故障由原 kernel-stack 1 项覆盖。

## 浮点独立专项

- `test-floating.js` 7 项，ShellBridge 下检查 x87 并发、切换恢复、清零、默认精度、异常、SSE 拒绝和结束回收。
- `test-output.js <普通 SerialLog 构建目录>` 6 项，隔离验证构建目录、临时任务、独立归档和符号定位。
- `test-decimal.js` 4 项，宿主与 Node 对照打印、读入、随机往返和错误边界。
- `test-calc.js` 1 项，ShellBridge 下检查实际 pvsh/gcmd 计算与错误提示。

## 统一入口：命令与接口

仓库根目录 PowerShell：`regression.ps1 -Suite <选择>`。`-List` 不构建、不启动 VM，显示计划中的 ID 和数量。默认总计最多 50 项、单组最多 20 项；表中标记全量的选择需要用户显式 `-Full`。开发步骤自动验收仍遵守 50/20 上限。

| 选择 | 用例数 | 范围 |
| --- | ---: | --- |
| `process` | 8 | 进程、故障隔离、抢占、资源与冷启动 |
| `policy` | 2 | 严格策略、权限、系统快照、跨页与全部退役编号 |
| `completion` | 5 | 完成记录与观察者生命周期 |
| `cli` | 1 | 结构化启动参数、显式管道与完成记录 |
| `managed-cli` | 12 | SCS2 管理协议、双路管道、慢读、取消、配额和故障 |
| `files` | 2 | 文件对象、授权、坏指针、版本提交与冷启动 |
| `persistence` | 4 | 独立文本/二进制持久化 |
| `pipes` | 1 | 管道基础与并发传输 |
| `terminal` | 1 | 文本会话后端与坏指针 |
| `interactive` | 1 | 根 Shell 直接创建与会话所有权 |
| `pipe-waits` | 9 | 管道阻塞与回收 |
| `completion-waits` | 6 | 完成记录阻塞等待 |
| `terminal-waits` | 11 | 字节读取、事件或字节就绪、输出背压及等待撤销 |
| `shell-waits` | 4 | Shell/SDK 等待、前台交接、零时长与分段 sleep |
| `infrastructure` | 8 | 日志和 4 个宿主模型 |
| `rtc-driver` | 1 | RTC 解码、采样和缓存，date 格式、PIT 进位、整数换算与内存 KiB 边界 |
| `shell-transport` | 6 | 私有宿主控制通道和帧恢复 |
| `shell-commands` | 2 | 真实 pvsh/gcmd、date、uptime、free 输出、多路径修改、补全、文件与复制集成 |
| `runner-rejects-failure` | 1 | 测试器拒绝客户机失败 |

`process` 和 `files` 包含各自的冷启动读取组；`persistence` 包含独立写入与读取组。这些数据依赖由注册表显式标明，业务套件不互相调用。

## 压力专项

`regression.ps1 -Suite stress`：9 项，包含 1 次显式资源基线准备和 8 次相同探针恢复循环。也可用 `-Suite process-stress`。不纳入普通 `core`。

## 独立系统专项（QEMU）

进程稳定独立专项：`test-process.js management <ShellBridge目录>` 9项（父/会话授权、等待对象、会话清理、孤儿、可见范围、CPU/子CPU、信息布局、短于tick运行）；`test-process.js create <目录>`4项（执行权、旧 3072 字节与新 128 KiB 共享边界、动态参数与环境、前台作业、4096缓冲、前台绑定）。均支持相同group加`--list`；不计入统一95项。

| 入口（tests/host/） | 用例数 | 范围 |
| --- | ---: | --- |
| `test-editor.js` | 16 | 正文、折行、查找、撤销、剪贴板、容量与分配失败 |
| `test-console.js --edit` | 11 | 查看、拒绝、交接、修改、保存、冷启动、冲突与空间不足 |
| `test-edit-commit.js` | 1 | ShellBridge 下编辑器发布后磁盘未确认 |
| `test-console.js --sdk` | 7 | 稳定私盘探针 screen_qa.cpp，按键次序、重定向和后台拒绝、故障与取消交还、连续命令、暂停恢复 |
| `test-pvsh.js --colors` | 4 | 色表、配置解析、编辑词法与帧布局 |
| `test-console.js --colors` | 5 | 配置初始化、刷新、输入原文和属性、回滚、重启 |
| `test-pvsh.js` | 2 | 命令帮助目录、宿主词法、延迟展开、列表及重定向语法 |
| `test-console.js --lists` | 4 | 状态、后台通知穿插、VGA 替代、定位与颜色、ESC 文件隔离、取消与暂停、清屏和退出、带引号的目标补全与历史重放 |
| `test-shell-redirect.js` | 9 | 单段文件流、合流、cat/grep/wc 多文件与跨块过滤、stat 元数据与身份、uniq/sort 字节分组与预算、tee 双路写入与冲突、打开顺序、head/tail 与提前关闭、自追加与写入及提交故障 |
| `test-tee-commit.js` | 1 | tee 发布后提交故障与非零状态 |
| `test-shell-chain.js` | 5 | 连接符与中断、展示内建、kill 参数及执行限制、多段绑定、回滚与复用、句柄峰值和退出故障 |
| `test-console.js --chain-exit` | 1 | 前台取消、确认退出与跨重启文件保存 |
| `test-console.js --read-vga / --read-vbe` | 7 / 6 | 两种原生视口下的过滤与后台交互，双进程文件身份只验一次 |
| `test-console.js --pipeline` | 5 | 输入回显、管道传输、关闭、回滚、控制、状态和慢读 |
| `test-console.js --jobs` 和 `--job-oom` | 4 + 1 | Shell 作业控制、单 PID 取消与通知、保存、退出、回收 |
| `test-job-events.js --background` 和 `test-console.js --background` | 各 1 | 后台输入暂停及编辑重画 |
| `test-job-events.js <ShellBridge 目录>` | 4 | Ctrl+Z、恢复模式、作业上限及任意等待 |
| `test-job-stop.js <ShellBridge 目录>` | 6 | 暂停边界、新成员、等待期限和退出回收 |
| `test-console.js <普通 BuildOnly 目录> --namespace` | 4 | 单根 Shell 导航、跨卷补全、PATH 与已有数据冷启动 |
| `test-console.js <普通 BuildOnly 目录> --root` | 4 | 普通版私有 Ring 3 探针检查禁执行、委派根边界、系统只读、跨卷路径和当前目录继承 |
| `test-console.js <普通 BuildOnly 目录> --startup` | 1 | 私有副本增加 hello-fixture.xqtb，验证 PATH、argv、HOME、PWD、标准流和返回码 |
| `test-console.js <普通 BuildOnly 目录> --persistence` | 3 | 装卷 hello、通配符与管道重定向、短路、多路径部分成功、更新/改名、删除后跨 QEMU 重启验证，保留其他文件 |
| `test-console.js <普通 BuildOnly 目录>` | 9 | 开机提示、阻塞空闲与键盘唤醒、编辑/历史、工作区及分页、Ctrl+C 取消、ASCII 输入、退出重启、滚屏与输入固定 |
| `test-boot.js <普通 BuildOnly 目录>` | 1 | PAVONIS.img 身份、MBR、ext2、计时器、普通启动隔离；ID 为 boot.ordinary |
| `test-boot.js --ram <RamOnly 串口 BuildOnly 目录>` | 8 | 构建身份、USB 根与 IDE 隔离、故障、E820 选址及小内存 |
| `test-boot.js --serial <串口 BuildOnly 目录>` | 7 | 发送、宿主采集、启动与故障、符号身份 |
| `test-boot.js --probe <只读探测目录>` | 3 | 无盘、容量不符和扇区边界，核对全程没有写入 |
| `test-boot.js --hp <HP 工作区目录>` | 12 | 私盘身份与布局、裸写冷读、工作区持久化、写入和刷新故障 |
| `test-boot.js --remote <HP 远程开发版目录>` | 5 | 编解码、只读拒绝、命令、文件、故障。原来的传输上限检查并入 `--case=files`，共用一次启动 |
| `test-boot.js --rehearse <部署目录> <救援目录>` | 18 | 在私盘上依次检查部署条件、安装、中断与恢复 |
| `test-boot.js --demand <普通 BuildOnly 目录>` | 8 | 大卷按需读取、USB 预载与选盘、故障、同通道取消、单盘升级和小内存 |
| `test-boot.js --disk <普通 BuildOnly 目录>` | 8 | MBR 布局、可重复构建、IDE/USB/SATA 启动、拔盘、卷选择和截断故障 |
| `test-event-waits.js <ShellBridge 目录>` | 8 | 严格策略能力发现、旧查询兼容、预置位/手动复位、广播/阻塞、重试保留原期限、超时/参数边界、关闭/复用、重复句柄权限、取消/故障回收；支持 --list，不自动加入 core |
| `test-thread-waits.js <ShellBridge 目录>` | 8 | XQTB 参数/初始栈帧/正常返回、退出记录与栈回收、超时/输出解除映射、detach/TID 复用、单消费者/自身/外进程拒绝、28 字节 v2 创建参数、64/1024 配额耗尽及恢复、动态栈回退/复用、精确句柄/TID 碰撞、取消/故障、最后活动线程与未领取记录；支持 --list，不自动加入 core |
| `test-memory-waits.js <ShellBridge 目录>` | 13 | 用户缓冲区数据页/低端页表 OOM、通知票据交接、原期限、原句柄关闭且副本存活、对端关闭、退出/解除映射归还预留、完成记录、join 单消费者及超时清理、终端请求快照、多缓冲区调用睡醒后重查；支持 --list，独立私有 VM，不自动加入 core |
| `test-maintenance.js <ShellBridge 目录>` | 4 | 共享维护预算、稀疏页表跳过、无关 VMA 缺页不重置游标、高低池公平、失效候选轮转；密集提交/清理由 cleanup 覆盖；支持 --list，独立私有 VM，不自动加入 core |
| `test-pids.js <ShellBridge 目录>` | 8 | PID 槽复用/旧 kill 拒绝、容量/畸形标识、历史完成记录取消隔离、映像失败回滚；Shell/文件/管道/Event/线程实际编号消耗；支持 --list，不自动加入 core |
| `test-ranges.js <ShellBridge 目录>` | 2 | 范围事务准备/提交/元数据替换、通知与原期限、回滚和退出接管；--list 预览，不自动加入 core |
| `test-file-streams.js <ShellBridge 目录>` | 7 | 定向文件流、共享位置、读期间改权与取消、匿名页恢复、并发追加、ATA 部分错误、文件与管道串接和宿主双路排空。先 --list，使用私有 ext2 夹具 |
| `test-pipe-capacity.js <ShellBridge 目录>` | 3 | 双端、慢读、八段链容量与请求大小对照。先 --list，独占运行，输出计时、阻塞及页数报告 |
| `test-cleanup.js <ShellBridge 目录>` | 4 | 统一分批清理、嵌套对象先于完成发布、门禁内通知/绝对超时、准备取消与提交退出接管、磁盘等待时 HLT/内存回收及延后完成发布；支持 --list，不自动加入 core |
| `mm/page-cache/test.js <ShellBridge 目录>` | 6 | 文件页身份、AVL、SLRU 与持有 |
| `mm/page-cache/system.js <ShellBridge 目录>` | 5 | 不可变卷冷热读取、并发与故障 |
| `mm/page-cache/large-read.js <ShellBridge 目录>` | 1 | 按需测量 16 MiB 顺序读，比较旁路、冷读、热读与小窗口 |
| `mm/page-cache/read-patterns.js <ShellBridge 目录>` | 3 | 短读、分散访问和受限窗口热点保留 |
| `mm/page-cache/pressure.js <ShellBridge 目录>` | 6 | 分池压力、预算与后台准入，分三份报告 |
| `mm/page-cache/writable.js <ShellBridge 目录>` | 7 | 可写卷缓存、整文件失效与隔离，见[专项说明](../tests/host/mm/page-cache/README.md) |
| `test-memory.js images <ShellBridge 目录>` | 7 | 4 GiB 和 2 GiB 单核/E820 与高页、定向映像/页表 OOM 回滚、XQTB 启动与稀疏驻留、线程栈复用 |
| `test-memory.js anonymous <ShellBridge 目录>` | 7 | 匿名映射、整窗稀疏预留、跨页 I/O、定向 OOM/首次触页故障及可写副本注入隔离 |
| `test-memory.js heap <ShellBridge 目录>` | 7 | SDK 分配与容量、四线程、独立大块、`realloc`、预留失败重试、hot/cold 缓存及内核实际丢弃后的重建 |
| `test-disk-waits.js <ShellBridge 目录> <普通目录>` | 4 | 并发快照/冷恢复、IRQ 等待进展与终止/输出寿命、无盘启动、忙命令与租约控制隔离；显式 --list，不加入 core |
| `test-memory.js reclaim <ShellBridge 目录>` | 9 | 水位与准入、按评分和驻留页排序、回收后补页、low-only 页表恢复、有限失败、并发/竞争与取消预留、受管进程组与真实 Shell 会话的同组回收 |
| `test-memory.js purgeable <ShellBridge 目录>` | 5 | 可丢弃 ABI、锁计数、LOW 丢弃和重建、CRITICAL 回收顺序及最后解锁重启丢弃 |
| `test-memory.js pools <ShellBridge 目录>` | 5 | 双池阈值和定向回收、低端数据页迁移及目标分配失败重试、纯低端兜底与回收、全局匿名准入 |
| `test-kernel-stack.js <ShellBridge 目录>` | 1 | 独立 VM 核对内核栈溢出进入双重故障任务门，打印线程与栈槽后停机 |
| `test-kernel-sleep.js <ShellBridge 目录>` | 3 | 六类睡眠终止解栈、同组回收先撤销后关闭、长系统调用内 IRQ 进展 |
| `test-memory.js vma <ShellBridge 目录>` | 2 | 映像和工作线程栈的 VMA 登记失败回滚及资源复用 |
| `test-memory.js mprotect <ShellBridge 目录>` | 6 | 整区权限校验和恢复、未驻留与驻留页的写保护故障、跨页 I/O、缺页重试 |
| `test-memory.js e1 <ShellBridge 目录>` | 6 | 匿名权限拆分与合并、分配身份、旧基址要求、片段上限、VMA 节点分配失败回滚及可丢弃条件 |
| `test-memory.js e2 <ShellBridge 目录>` | 6 | 尾部与中间解除映射、配额、跨片段及非法范围、空洞复用、VMA 节点分配失败回滚、阻塞读唤醒时按当前映射校验 |

上述入口均支持 `--list`（内存入口为 `test-memory.js images --list`）。内存用例按实际探针/配置契约执行计数，详细断言列在报告 conditions 中。默认配置为 4096 MiB、单核，并用 QMP 核对。定向注入覆盖映像、页表和匿名页的分配失败与回滚。

`test-pipe-waits.js`、`test-completion-waits.js`、`test-terminal-waits.js` 和 `test-shell-waits.js` 使用统一注册表，分别为 9、6、11、4 项，参数均为 `<ShellBridge 目录>`。它们与同名 `-Suite` 选择共用完全相同的用例，不额外计数；支持 `--list`。报告为 `Build Output/dev/runs/regression-check-*/regression-report.json`。

## 测试框架检查

| 入口（tests/host/） | 数量 | 范围 |
| --- | ---: | --- |
| `test-regression-plan.js` | 12 | 去重、固定 ID、数量上限、依赖顺序、漏跑/重跑和报告身份 |
| `test-report-summary.js --group contracts` | 18 | 报告契约与失败状态 |
| `test-report-summary.js --group selections` | 4 | 功能选择与范围校验 |
| `test-report-summary.js --group io` | 12 | 报告读取、损坏/缺失报告与失败详情 |

报告检查三个组分别为 18/4/12 项；默认全部 34 项超过日常专项上限，应按修改范围选择组。计划检查独立为 12 项。

## 宿主逻辑与模型（不启动 QEMU）

| 入口（tests/host/） | 数量 | 范围与驱动 |
| --- | ---: | --- |
| `test-user-heap.js` → `test-user-heap.cpp` | 20 | 编译同名 C++，验证大小类、对齐、复用、realloc、hot/cold 缓存、解除提交后的重建及调试涂抹 |
| `test-mm-boundaries.js` → `test-mm-boundaries.cpp` | 10 | 编译同名 C++，验证地址溢出、E820、活动页目录、权限、准备先于分配、部分落页 OOM 和用户复制 |
| `test-identifiers.js` → `test-identifiers.cpp` | 6 | 编译生产编号算法，验证缩小代数耗尽、预留撤销、陈旧/畸形标识、cookie 均衡与不回绕 |
| `test-vfs.js reference / path / range / authority / prepare / cleanup / dirabi / sdk / client / block / selection / concurrency / reclaim` → `vfs/test-*.cpp` | 6 / 4 / 6 / 3 / 3 / 3 / 3 / 5 / 3 / 6 / 4 / 12 / 5 | 编译正式 VFS/SDK/文件助手及块设备/卷选择；共63项；dirabi/sdk/client另含 i386 编译；显式选组并支持 --list，不加入统一 core，详见 [专项说明](../tests/host/vfs/README.md) |
| `test-task-queues.js` → `test-task-queues.cpp` | 6 | 编译生产 FIFO/定时堆/反馈队列，验证96节点、撤销、容量、tick回绕、同期限次序、额度累计和代数提升后的选择/撤销/新线程竞争 |
| `test-vm-config.js` | 4 | 配置参数、QMP 身份及开发/发行/测试入口一致性；使用模拟 QMP，不启动 VM |
| `test-keyboard.js` | 1 | 编译 `test-keyboard.cpp` 和生产键盘解码；`Source Code/verify-system.js` 直接转发到此入口 |
| `test-src32-refactor.js --group diagnostics` | 4 | 编译并验证 klog；纳入 infrastructure |
| infrastructure 中的 C++ 模型 | 4 | `test-terminal-model.cpp`、`test-pvsh.cpp`、`test-line-edit.cpp`、`test-line-model.cpp` |
| rtc-driver 中的 C++ 模型 | 1 | `test-rtc.cpp`；验证生产 RTC 解码、采样、缓存、日期输出与本地计时边界 |

前六个入口支持 `--list`（VFS 先指定组名），报告分别为 `Build Output/dev/runs/user-heap-*`、`mm-boundaries-*`、`identifiers-*`、`vfs-<group>-*`、`task-queues-*`、`vm-config-*` 下的 JSON。这些独立宿主项不计入统一注册表。C++ 文件由对应驱动编译，不另算一次测试；内部断言也不另计数。

## 客户机探针与辅助模块

客户机源码由宿主套件驱动，不独立计数。`tools/build-user.js` 是程序与源码对应关系的唯一构建入口；所有下列探针仅打包进 ShellBridge 镜像。

| 源码（tests/guest/） | 镜像程序 / 所属功能 |
| --- | --- |
| `cli_tests.cpp`、`completion_tests.cpp` | clitest / 管道 CLI；comptest / 完成记录及等待 |
| `file_tests.cpp`、`pipe_tests.cpp`、`terminal_tests.cpp` | fstest / 文件、匿名内存；pipetest / 管道；termtest / 文本会话 |
| `interactive_tests.cpp`、`policy_tests.cpp` | brokerqa / 前台作业与 Shell；poltest / 策略与分页 |
| `heap_probe.cpp`、`image_probe.cpp` | heaptest / SDK 堆；imageprobe / 宽映像及高页 |
| `reclaim_probe.cpp` | reclaim / 回收、双池、改权与范围事务；包含 `cleanup_probe.h`、`maintenance_probe.h`、`range_probe.h`、`memory_wait_probe.h` |
| `probe.cpp`、`spin.cpp` | probe 的 /fault、/iofault、/udfault、/sse、/x87、/mmx 模式；spin 独立编译 |
| `thread_stack_probe.h` | imageprobe 调用的工作栈采样、线程入口检查、失败回滚与重试 |
| `event_probe.cpp/.h`、`pid_probe.cpp/.h`、`scheduler_probe.cpp/.h`、`thread_probe.cpp/.h` | 链接到 probe 的组件，由相应宿主专项调用；不是独立 XQTB |
| `handle_fixture.h` | Event、管道、终端探针共用的句柄容量夹具 |

正式命令由 ext2-system/vm.js 的真实 pvsh/gcmd 测试覆盖；控制通道仅承担测试协议。

## 目录职责与重复覆盖边界

| 位置 | 职责 |
| --- | --- |
| tests/host/test-*.js | `test-core.js` 负责统一调度，`test-summary.js` 读取结果；其他为可运行入口；按上面的系统专项、宿主逻辑、框架三类选择 |
| tests/host/*.cpp | 宿主模型或生产算法适配；由表中 JS / infrastructure / rtc-driver 驱动 |
| tests/host/suites/ | 按进程、文件、IPC、内存维护等模块组织的业务实现，业务套件不相互调用 |
| tests/guest/ | Ring 3 探针、组件和夹具 |
| tests/support/ | ID 清单、选择/计划/记录器、VM 与观察工具 |
| tests/fixtures/ | 长期保留的真实文件系统镜像、独立 Linux 清单/摘要及生成工具；不随临时探针删除 |
| tests/development/ | ext2 VM mount/slot3/bad/unsupported/rollback/ambiguous 各 1 项，独立 UUID 构建另 1 项；B 的 Ring 3 ext2-4096/1024/2048/rev0 为 8/2/2/1 项；C faults memory/cleanup 各 2、io 2 项。临时入口与受控夹具的启用和收尾条件见 [INDEX](../tests/development/INDEX.md)；不加入默认稳定回归 |

同一个阻塞等待从独立入口与统一入口运行，执行的是同一份用例，不是两套覆盖。宿主模型验证算法边界，真实 VM 验证 ABI、权限、调度与资源回收，不能按同名功能互删。Shell 通道中的 echo/pwd/解析错误用于协议、状态与恢复序列；Shell 命令测试用于命令语义，保留两者。

同一状态下读取同一输出的多条断言共用一次命令响应，不按属性数量重复执行命令。

## 查看已保存结果

统一回归使用 `test-summary.ps1 -RunDirectory '<本轮回归目录>'`；独立专项使用 `test-summary.ps1 -ReportFile '<本次精确 JSON 路径>'`。成功只看摘要；失败再查看摘要列出的失败项及对应日志片段。详见 [操作说明](testing.md#读取结果)。摘要不会重跑，也不重新校验当前源码/启动镜像。独立报告模式只核对已记录状态、非空且不重复的 ID 和可用的执行数量，不替代专项自身的计划及构建身份校验。

独立 `test-task-liveness.js <ShellBridge目录>`：5项，支持 --list；用户门禁/磁盘锁交错、公平性、实际运行周期和慢设备回收。保持统一入口的固定ID数量不变。

工作栈内存专项：`node 'Source Code/tests/host/test-stack-memory.js' <ShellBridge目录>`，4 项（先 `--list`），报告 `stack-memory-report.json`。独立固定 ID `memory.stack.*`，不加入统一 94 项注册表。选择组合见 TESTING.md。

11.4 的 `tests/host/test-xqtb-system.js` 先用 --list 预览，再传 ShellBridge 构建目录。一台私有 VM 运行 11 项，报告 xqtb-system-report.json。

| ID 前缀 | 项数 | 覆盖 |
| --- | --- | --- |
| xqtb.load | 5 | 非法文件、分配回滚、大文件与纯 BSS、写保护 |
| xqtb.bss | 2 | 文件页尾跨页输出、恢复及持续 OOM |
| xqtb.stack | 2 | 递归与向量、循环回收、溢出隔离 |
| xqtb.shell | 2 | 符号与同名回退、命令查找与补全 |

稳定独立作业专项：`node tests/host/test-jobs.js <ShellBridge目录>`，5项，支持`--list`，报告jobs-report.json；不计入统一95个ID。覆盖取消、原始输入、组长先退、多成员输入、慢存储解栈。

调度稳定独立专项：test-scheduling.js 2项（调度字段/前缀兼容/累计降级、长唤醒取样；--latency仅后者1项），test-scheduling-console.js 1项（私有负载下PS/2到VGA延迟）；test-task-queues扩展至6项。统一注册表固定ID数量不变，分步组合见TESTING.md。

稳定新增专项：test-console.js --audit5、--oom1、--oom-large-shell1（普通构建目录）；test-memory-performance.js2及--cleanup2（ShellBridge目录）。预览使用--list加相同选项，选测组合见TESTING.md。

只读 ext2 稳定独立专项：`tests/host/test-ext2.js` read 16 / reject 9（各先 --list），实现位于 tests/host/ext2，长期 Linux 镜像、证据及生成脚本位于 tests/fixtures/ext2。不计入统一 94 项。

ext2 镜像与只读内存设备稳定专项：`tests/host/test-ext2.js image <本轮构建目录>`，8 项（先 --list），先 BuildOnly；Windows 原生生成、生产后端完整读取、空数据盘、跨块组/间接块、只读/边界、确定性/溢出/非法输入及 Debian fsck。B0 提升后无临时活动登记，不加入统一 94 项。

VFS 回收基础稳定独立组：test-vfs.js reclaim 5 项，覆盖任务/fence、代数等待、失败预算、卷锁和最后引用。不是实际 ext2 磁盘回收验收；不改变统一 94 项。

可写 ext2 稳定独立专项：`tests/host/test-ext2.js` write 19 / write-faults 8 / write-order 14（先 --list）；write 合并原状态基础，write-faults 覆盖 8 类操作的逐读/逐写/flush 故障；write-order 14 类操作穷举逐写前缀与刷新窗口有效写子集，逐状态执行 Linux 检查与只读挂载内容核对。实现位于 tests/host/ext2/write，正常镜像及两个中断场景使用 WSL Debian 独立检查。无临时活动登记，不加入统一 94 项；不替代正式调用者和 PIO 时序验收。

10.2 C 稳定系统专项位于 tests/host/ext2-system：test 4、vm 2（与 shell-commands 二选一，linux 和 lifecycle cold 均复用本轮已停止的 VM 磁盘）、linux 1、matrix 8/readonly 2、faults memory 2/cleanup 2、io 2、lifecycle cold 2/performance 3、review 6（含 ls 跨页排序、元数据错误及预算）、commit-failure 1、host-check 11、recovery 2。除 shell-commands 外不加入统一 94 项；先预览并显式传本轮构建目录。普通 test-console.js --fallback 1；控制台 audit/OOM/调度 8 项使用 ext2 私有替换夹具。固定旧隔离入口已删除，matrix 和 cleanup 承接有效覆盖，见 [卷隔离](volume-isolation.md)。

大盘专项 `node "Source Code/tests/host/ext2-system/large-disk.js" <ShellBridge 目录>` 共 4 项，先 --list，使用私有稀疏镜像验证边界分区、512 GiB 整盘、首次建盘和旧盘扩容。

发行启动器专项：`node "Source Code/tests/host/test-release.js" <本轮普通 BuildOnly 目录>`，2 项，先 `--list`。直接运行发行 launch.ps1 的无窗口测试模式，覆盖新目录实际盘映射、中文路径非清洁盘修复及可写屏幕；使用私有目录和独立 QMP 端口。该入口必须运行真实启动器，不能由 specialty.js 的 ShellBridge VM 启动替代。
