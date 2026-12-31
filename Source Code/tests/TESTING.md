# 按模块选择测试

调整 COFF 调用图、栈检查或回调预算时，先用 `node "Source Code/tests/host/test-clang-stack.js" --list` 预览 20 项，去掉 --list 运行。单项复查可在预览和执行时同时加 --case=编号。用 test-summary.ps1 -ReportFile 读取打印的精确 clang-stack-report.json。实际对象使用[正式构建](../../Documentation/Modules/boot.md#内核编译与栈检查)验证，按变体核对 kernel-*.stack.json。修改溢出探针另选 test-kernel-stack.js 1 项。只读探测编译条件变化另选 test-boot.js --probe 3 项。

仅核对编号编码用宿主 test-identifiers.js 6。容量调整按编号寿命行核对 pids 8、policy 2、process 8、completion 5、Event 8、线程 8、普通启动 1。改到文件和管道满表夹具时追加 files 2、pipes 1，Shell 句柄测量加 test-shell-chain.js 5，共 48 项。终端继承改动另加 interactive 1，共 49 项。桥接启动自检覆盖跨表撤销、分段分配失败和等待中增长。探针以 SystemInfo 上报容量核算，PID 专项按实际容量校验签发数。

用户态平台目录、公开头和静态构建输入一起迁移时，选 `test-xqtb.js` 10 项、统一 `-Suite 'policy,shell-commands'` 4 项、普通 `test-console.js --pipeline` 5 项与 `--edit` 11 项、远程 `test-boot.js --remote --case=commands` 1 项，共 31 项。统一入口加 `-List`，各专项先用 `--list` 代替目录并保留选项。xqtb.reproducible 已包含独立 hello、pvsh、gcmd、edit、conhost 输入隔离和批量产物对照。涉及运行时、装载或终端行为变化时按下方对应模块选测。

产品版本改动选普通 test-boot.js 1（Loader、清单与许可）、普通 test-console.js <目录> --colors 5（欢迎画面与 pavofetch）、串口 --serial 7（内核版本）和远程 --remote <目录> --case=commands 1。共 14 项，先以 --list 替换相应目录。

构建输出、临时目录与归档使用 `node "Source Code/tests/host/test-output.js" --list` 预览 6 项，用本轮 `dev.ps1 -BuildOnly -SerialLog -DebugLog` 的普通构建目录替换 --list。也可指定 -HpWorkspace -Remote -SerialLog 构建核对 SDK 与静态运行库归档。只在本轮隔离树验证重复初始化、目录归属、临时目录重建、归档校验、原目录移走后符号定位和损坏冲突。摘要用打印的 output-report.json。普通入口变化加 test-boot.js 1，统一回归路径用 `regression.ps1 -Suite policy` 2 项（先 -List），串口采集入口加 --serial 7，独立应用构建加 test-xqtb.js 10，十进制专项输出变化加 test-decimal.js 4。合计 30 项，按实际变化选择。

14.9 硬件交接见[实测矩阵与报告](../../Documentation/HP-Acceptance.md)。按需选择普通 test-boot.js 1 项、--ram 8 项、--serial 7 项和 --remote 9 项，分别使用匹配开关的独立构建。--ram uuid 使用无磁盘驱动的测试副本，禁止修改基线或将故障副本用于安装。真机结果与 QEMU 结果分开登记。仅改说明无需重跑。

14.7 保留数据部署演练用 `node "Source Code/tests/host/test-boot.js" --rehearse --list`，18 项依序共用基线，先验证旧标拒绝、私盘备份、离线改标与 UUID，再从部署及救援启动读取迁移前文件。用同一份源码执行两次 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote`，将 --list 替换为第二次构建目录和第一次构建目录（部署、救援）。仅在支持稀疏文件的 Windows 本地工作区运行，依赖 fsutil、WSL Debian 的 e2fsprogs。只创建 QEMU 私盘，不能传入目标设备。报告为 boot-rehearsal-report.json。选卷、持久化另选 selection 4、persistence 4。

14.6 远程开发镜像在下方 HP 构建命令追加 `-Remote`。执行 `node "Source Code/tests/host/test-boot.js" --remote --list`，用本轮构建目录替换 `--list`。共 9 项（编解码、只读、命令、文件与传输上限、故障、安装确认及回执、安装断线、版本生命周期、安装错误）。16.1d 用 --case=versions 验证候选、切换、回退、旧 PID、重启、卸载和损坏目录，再选 install、cancel-install、install-errors（容量不足、错误映像、目录提交冲突）。--case=install 还验证确认页打开前和打开后 Ctrl+C 均交给前台作业、请求保留、重复 Ctrl+G 不作决定、Esc 拒绝及 Ctrl+Y 批准。16.1c 单选 --case=install 或 --case=cancel-install，安装用本轮 sdk 和私盘 PS/2 确认，可选 `--case=files`（含传输期间本地 ps）。codec 覆盖半帧重启和超时输出，仅用 QEMU 私盘。实机另按 Documentation/Stage-14.md 验收。固定的两次启动、15 请求实机记录用 `node "Source Code/tools/hardware/verify-remote.js" --list` 预览，将 --list 替换为采集目录，离线复核 4 项，摘要用该目录下的 remote-report.json。

HP 工作区使用 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog`。仅对指定 HP 和 QEMU 私盘生效，**符合条件时会写 P2**。测试入口 `node "Source Code/tests/host/test-boot.js" --hp <本轮目录>`，先以 `--list` 替换目录。12 项，覆盖缺盘、序列号、布局、UUID、脏卷与卷标诊断、部分样本、仅非远程调试私盘的裸写冷读、PAVO 工作区冷读、旧卷标拒写、写失败、刷新失败；均核对 exit 后 VGA 和 COM1 停机状态。支持 `--case=workspace` 等单选，报告为 boot-hp-report.json。实物步骤见 Documentation/Stage-14.md，严禁将真实设备作为 QEMU 夹具。

HP 只读 PCI/IDE 探测使用 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -ProbeReadOnly -SerialLog -DebugLog`，再用 `node "Source Code/tests/host/test-boot.js" --probe <本轮目录>`，先以 `--list` 替换目录。共 3 项，覆盖无盘、非目标容量、同容量 qcow2 的 LBA28/48 分界与末尾，QMP 核对无写入和刷新。报告为 boot-probe-report.json。私盘用 qemu-img 和 qemu-io 创建，不连接真实设备。块层变更另选 block 6。

文件缓存选测按实际影响组合。仅改替换或晋升时选基础 6、系统卷 5、分池压力 6、可写卷 7、ext2 read 16、普通 boot 1，共 41 项。改到 ext2 的 read_cb 时纳入 ext2 read 16。改后台匿名准入时纳入 anonymous 7，建线程准入纳入 thread-waits 8，调度主循环按影响纳入 process 8 和 shell-waits 4。按独立改动拆步选测，先去重，每步最多 50 项。

可写卷读取、修改和失效用 `node 'Source Code/tests/host/mm/page-cache/writable.js' '<ShellBridge 构建目录>'` 7 项，先用 `--list`。组合 VFS range 6、concurrency 12、cleanup 3、files 2、persistence 4、disk-waits 4、普通 boot 1，共 39 项。详见[文件缓存专项](host/mm/page-cache/README.md)。

ATA 多扇区 PIO 使用 `node 'Source Code/tests/host/test-ata-read.js' '<ShellBridge 构建目录>'` 6 项，先 `--list`。私有 IDE 1、3 原始盘验证 READ MULTIPLE 分组与短尾、卷尾、非对齐、错误前缀、提前 IRQ、丢 IRQ 后双盘降级及普通再读。ext2-system/io 在同一文件用例核对分组与普通 PIO 的不同确认粒度。另选 block 6、disk-waits 4、ext2-system/io 2、普通 boot 1、大文件两种块大小各 1，共 21 项。报告为 ata-read-report.json。

大文件顺序读按需单独运行 `node 'Source Code/tests/host/mm/page-cache/large-read.js' '<ShellBridge 构建目录>'` 1 项，先用 `--list`。默认 1 KiB 块，脚本名后加 `--4k` 单独预览和运行 4 KiB 块 1 项。同内核比较旁路、冷读、热读、容量不足。QEMU 分组验收要求每组 16 扇区，按每条命令计算 IRQ 并单列实际睡眠。详见[测量说明](host/mm/page-cache/README.md)。

文件缓存分池回收、内存等待和后台准入用 `node 'Source Code/tests/host/mm/page-cache/pressure.js' '<ShellBridge 构建目录>'` 6 项，先用 `--list`。组合 pools 5、reclaim 9、purgeable 5、maintenance 4、memory-waits 13、普通 boot 1，共 43 项。全持有与预算耗尽的独立探针已合入基础组 pins，改动此路径另加基础组 6 项。

不可变系统卷读取（`vfs/cached_read.cpp`、`node.cpp`、ext2 启动注册及加载器）：`node 'Source Code/tests/host/mm/page-cache/system.js' '<ShellBridge 构建目录>'` 5 项，先用 `--list`。组合 VFS reference 6、range 6、ext2 read 16、process 8、普通 boot 1，共 42 项。资源基线以测试通道分批清空后为准，测量冷/热读取之间不清空。

文件页缓存基础（`mm/page_cache.cpp`、Cache 页归属）：独立专项 `node 'Source Code/tests/host/mm/page-cache/test.js' '<ShellBridge 构建目录>'` 6 项，先用 `--list` 预览。新增页类型及双池试分配时选 pools 5、process 8、images 7、anonymous 7、普通 boot 1，共 34 项。仅检查缓存基础，不覆盖 VFS 读取或调度回收。见[文件缓存专项](host/mm/page-cache/README.md)。

11.4 的宿主 ELF 校验器、入口汇编、链接脚本、应用发现与构建工具用 `node 'Source Code/tests/host/test-xqtb.js' --list` 预览，去掉 `--list` 运行 10 项。需要 WSL Debian 的 Clang/LLD、libc++-19-dev, libc++abi-19-dev, libclang-rt-19-dev, libunwind-19-dev、NASM、LLVM 19、GDB、tar。用 `test-summary.ps1 -ReportFile` 查看本轮精确 xqtb-report.json。此专项不启动 VM，改到共用的线程探针或映像检查时另选 thread-waits 8 和 images 7。

16.1b 执行来源用 node "Source Code/tests/host/test-installed.js" --list 预览，换成本轮 ShellBridge 构建目录运行 5 项。私盘验证拒绝、封存、装载和 Shell 权限，配合 test-vfs.js concurrency 的硬链接和预先暂存替换。

11.4 系统专项用 `node 'Source Code/tests/host/test-xqtb-system.js' --list` 预览，以本轮 ShellBridge 构建目录替换 --list。共 11 项，复用一个私有 VM，报告为 xqtb-system-report.json。

- 加载 5 项覆盖格式、分配回滚、8 MiB 文件、384 MiB 纯 BSS 和只读权限。独立 ELF 和错误 ABI 副本归 process，实际并发改写归 ext2-system/review.js。
- BSS 2 项覆盖跨页输出、缺页重试和持续 OOM。主栈 2 项覆盖递归、向量、循环回收和溢出隔离。稀疏驻留选 images，参数编码选 managed-cli。涉及主栈时按下表追加 stack-memory、thread-waits 或 crash。
- Shell 2 项覆盖同名程序、符号回退、命令查找与补全。涉及回溯、作业或 Shell 命令时按下表选测。

USB 只读实验镜像用 `.\dev.ps1 -BuildOnly -RamOnly -SerialLog -DebugLog`。`node 'Source Code/tests/host/test-boot.js' --ram <本轮目录>` 8 项，先以 --list 替换目录。覆盖构建身份、USB、IDE 克隆与数据盘隔离、错误 UUID、截断、64 MiB、小范围和重叠 E820。自定义 E820 夹具与正式 Loader 共用 boot-layout 和 product-version 定义。共用路径改动按下方选普通启动、--disk、--demand。此组不接触实盘。

真机串口日志用 `.\dev.ps1 -BuildOnly -SerialLog -DebugLog` 构建。`node "Source Code/tests/host/test-boot.js" --serial <本轮目录>` 共 7 项，以 `--list` 替换目录预览。含宿主 UART（模拟收发重叠和回复优先）、采集回放、引导标记、无串口、Loader 错误、Panic 和符号身份。修改共用 UART 加 shell-transport 6，日志改动按下方组合选择。实物插拔另验。

崩溃报告与日志（独立稳定专项，用 `--list` 替换目录预览）：

- `node 'Source Code/tests/host/test-crash.js' '<ShellBridge 构建目录>'` 6 项。完成记录与用户回溯变更选 process、completion、completion-waits、shell-waits 共 23，thread-waits 8 和普通启动 1，合计 38 项。
- `node 'Source Code/tests/host/test-dmesg.js' '<ShellBridge 构建目录>'` 2 项。日志与内核诊断选 diagnostics 4、policy 2、shell-commands 2、kernel-stack 1、普通启动 1，合计 12 项。

浮点与计算器（独立稳定专项，均先以 `--list` 替换目录或追加到无参命令预览）：

- 调度器 x87 状态、首次使用、异常与回收：`node 'Source Code/tests/host/test-floating.js' '<ShellBridge 构建目录>'` 7 项。修改用户编译选项时合并 thread-waits 8、process 8、shell-waits 4、普通控制台 9、images 7、kernel-sleep 3、kernel-stack 1、普通启动 1，共 48 项。
- SDK 十进制转换：`node 'Source Code/tests/host/test-decimal.js'` 4 项，宿主 LLVM-MinGW 和 Node，无需镜像。数学与表达式：`node 'Source Code/tests/host/test-calc.js' '<ShellBridge 构建目录>'` 1 项，使用真实 pvsh/gcmd。合并 shell-commands 2 和普通启动 1 共 8 项。
- 使用本次输出的准确 JSON 路径运行 `test-summary.ps1 -ReportFile`。独立专项不加入固定 ID 注册表。


10.2 C 已将 ext2 设为唯一生产文件系统；不再设置候选宏。C 审查修正已按分步验收完成，报告和源码身份见 docs/ext2-c-implementation.md。正式 Shell 用 `regression.ps1 -Suite shell-commands`（2 项真实 pvsh/gcmd），宿主控制通道为 shell-transport（6 项）；稳定注册表 23 组 / 94 项（core 85、stress 9）。

C 选测：文件对象/旧入口删除用 files 2、persistence 4、policy 2；加载/RunSession 改动追加 process 8、managed-cli 12、interactive 1。宿主工具/注册表改动用 test-regression-plan.js 12、test-report-summary.js --group selections 4、test-vm-config.js 4、test-vfs.js selection 4。每步仍至多 50、专项至多 20，先预览。

稳定真实 ext2 集成位于 tests/host/ext2-system：vm 2、linux 1、matrix 8（readonly 2）、faults memory/cleanup 各 2、io 2、review 6、commit-failure 1、recovery 2、host-check 11、lifecycle cold 2/performance 3、test 4。每次显式传本轮目录，先 --list。1280 MiB performance 仅基线实现变化时运行，不自动重跑。原固定隔离夹具由 matrix 的选卷/全盘哈希与 faults cleanup 的资源寿命覆盖接管。


这是 AI 日常选测入口。先匹配本次修改的模块及符号，只读对应行；完整目录见 [test-catalog.md](../docs/test-catalog.md)，环境和操作说明见 [testing.md](../docs/testing.md)。不为查找命令逐个阅读测试实现。

单根目录 Shell 用 `node "Source Code/tests/host/test-console.js" <普通 BuildOnly 目录> --namespace`，先用 `--list --namespace`，4 项。覆盖导航与提示符、跨挂载点补全、PATH 优先级及带 PAVO 卷标的已有数据冷启动。

单根目录内核专项用 `node "Source Code/tests/host/test-console.js" <普通 BuildOnly 目录> --root`，先以 --list 替换目录，4 项。普通镜像私有探针验证数据盘禁执行、子目录根隔离、系统只读和跨挂载点路径。

按需引导专项用 `node "Source Code/tests/host/test-boot.js" --demand <普通 BuildOnly 目录>`，先以 --list 替换目录，8 项，可追加 --case=名称。含 WSL Debian 私有镜像分区、升级和 QEMU 64 MiB 启动。

普通硬盘引导专项用 `node "Source Code/tests/host/test-boot.js" --disk <普通 BuildOnly 目录>`，先以 --list 替换目录。共 8 项，含镜像布局与容量、IDE/USB/SATA、拔盘、选卷、卷标和截断。可在预览和执行时追加相同的 --case=名称。整组选测时由 selection 和 unplug 分别覆盖裸 IDE 与 USB 3，单选 transports 仍验证 IDE、USB 2 和 USB 3。使用普通启动器和私有盘，核对关机后的系统盘内容。普通启动另计 1 项。

## 选择与执行规则

1. 根据改动行为选择下表命令。`task/process.cpp` 等共享文件按修改的函数/系统调用判断，不能因为文件相同就运行所有子系统测试。
2. 运行前简述“修改模块、选择的套件及原因、预计用例数”。统一入口先加 `-List` 预览；数量以实际计划为准，表内数字只作参考。
3. 只运行直接相关项。每步累计最多 50 项、每专项最多 20 项；不把上限当目标，不以拆批方式规避累计上限。通过后停止，只有新的修改、失败或明确的未验证影响才重跑/扩大范围。
4. 只有“追加条件”成立才增加对应项。不能为求保险默认追加 core、测试器检查或压力；`-Full` 只供用户显式要求全量时使用。
5. 同一轮组合共享一次构建；独立专项复用同次且身份仍匹配的构建。源码/测试身份改变后遵守现有重建检查，不修改记录来强行复用旧镜像。
6. 成功只读取摘要；失败只读取失败用例对应的日志片段。统一回归用 `test-summary.ps1 -RunDirectory <本轮目录>`，独立专项用 `test-summary.ps1 -ReportFile <本次精确JSON路径>`，不自动选择旧报告。报告检查仅在修改报告或测试框架时运行。文档/目录说明修改只检查命令和链接，不自动启动系统回归。
7. 没有匹配项时，沿受影响接口补充小范围验证并说明原因；不要回退到全量扫描。新增功能先按 [临时测试规则](development/README.md) 建立专项。

## 模块 → 默认命令 → 追加条件

ext2 正式双卷启动：`node 'Source Code/tests/host/ext2-system/test.js' <本轮构建目录>` 4 项；真实 Shell 用 shell-commands 2 项，Linux 校验用 ext2-system/linux.js 1 项，接收同次独立 VM 或统一回归的 shell-commands 报告。普通启动用 boot 1。

ext2 镜像生成与内存块设备（10.2 B0）：`node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'` 8 项，先 --list。先用普通或 ShellBridge BuildOnly 生成并保存本轮构建目录中的 ext2 镜像及哈希；镜像专项验证完整源文件、只读内存设备、确定性、容量失败、非法输入、跨块组大文件和 Debian e2fsck -fn。新增内核单元构建两种镜像并审计内存设备回调栈；构建镜像脚本变化加普通 boot 1。不更改或验证 B/C 的根目录/加载器切换；不追加写后端全套。

ext2 可写后端（10.2 A）：稳定 `node 'Source Code/tests/host/test-ext2.js' write` 19 项、`write-faults` 8 项、`write-order` 14 项，均先加 `--list`。write 合并状态基础，覆盖正式显式可写挂载、分配/三级映射、文件/目录/发布、flags/HTree/属性、OOM/ENOSPC、回收与 WSL Debian 双向往返；write-faults 遍历 create/mkdir/remove/rename/truncate/stage/reclaim/commit 的实际写/flush 失败边界。仅使用本轮私有镜像，Linux e2fsck -fn 正常基线不允许修复掩盖错误；中断场景单列 -fn/-p/修复后 -fn。Linux 不可用记失败。修改读解析器加 read/reject；回收核心改动加 reclaim；新增单元构建两种镜像并审计实际回调栈。后端宿主覆盖不冒充正式 Shell/PIO 集成，调用者切换仍按阶段计划验收。

ext2 普通文件连续读取合并使用 read 16（含三种块大小、热页分隔、跨间接索引）和 reject 9（含 partial-io 的前缀、碎片与错误顺序），另选 ext2-system/io 2、system-cache 5、writable-cache 7、disk-waits 4、普通 boot 1、large-read 两种块大小各 1，共 46 项。

测试样本标识与证据更新后选 test-ext2.js read 16 和 write 19，先 --list，分别检查 PAVOSEG1、共享扩展属性和 Linux 往返。非法 Note 输入改变时另选 test-xqtb.js 10。

只读 ext2 后端（`src32/fs/ext2/`）：稳定 `node 'Source Code/tests/host/test-ext2.js' <read/reject>`，读取 16 项、拒绝与回滚 9 项，先 `--list`；真实 Linux 镜像覆盖三种块大小、revision 0/1、大文件、目录和回滚。新增编译单元构建普通/ShellBridge 两种镜像；初始化变化加普通 boot 1，卷选择变化加 matrix 8。此宿主入口不验证正式 syscall；真实接入见下方 Ring 3 专项，C 故障验收见下方专项。

ext2 开机挂载与故障：正式 matrix 8 项验证缺盘、坏卷、格式、歧义及槽位；faults.js memory/cleanup 各 2 项，io.js 2 项，先 --list。memory 验证真实匿名页/页表 OOM 与同名非可信程序拒绝注入；cleanup 验证设备/锁/深路径等待的退出接管；io 验证已确认前缀与后续 S_IO。普通启动追加 boot 1；权限变化追加 policy 2。原 ext2qa 与固定 test_fixture 已删除，探针仅编入 ShellBridge 的 fstest/brokerqa。

新 VFS 回收 fence 基础（vfs/reclaim、OpenFile 引用归还）：`node 'Source Code/tests/host/test-vfs.js' reclaim` 5 项，先 --list；任务所有权、完成早于等待登记、首错移交/真实预算、同卷提交互斥、最后 NodeRef 释放后才等待。forget 签名/引用释放变化加 reference 6、path 4、range 6、prepare 3、cleanup 3、dirabi 3、sdk 5、concurrency 12，共 47；仅新增任务核心不重复整个组合。新增单元构建两种镜像；实际 Object 等待队列/完成发布接入后选系统 cleanup/process。工作线程/开机接入选 reclaim 5、process 8、shell-waits 4、cleanup 4、普通 boot 1、test-pids 8、test-thread-waits 8，共 38；process 的开机契约含 ShellBridge 合成后端自检，使用真实 Object/工作线程核对 Waiting 不在 runnable 队列、槽位保留、跨睡眠批次和失败移交后完成。它不访问真实 ext2 磁盘，不能充当 Linux 写入互操作证据。

新 VFS 睡眠并发（node/io/path/mount/observation）：`node 'Source Code/tests/host/test-vfs.js' concurrency`，12 项，先 `--list`。组合 reference 6、path 4、range 6、prepare 3、cleanup 3、dirabi 3、sdk 5、client 3，共 45 项；覆盖唯一加载、直接锁交接/取消、重复发布/确认、保存期间读取、独立目录并行遍历、非独占创建竞争、删除后旧目录引用、沿途目录移动重查、无关路径不失效、挂载交错及混合/共享/私有 Stage 固定种子交错。prepare 的 before-effects 同时验证真实请求层并发创建。种子固定、总操作数有界，失败保留报告及日志，不表示每把锁都已被独立验证。生产两种镜像检查栈预算；卸载影响启动卷时加 matrix 8、普通 boot 1（按本步预算选测） 项，不追加 legacy 套件。

内核 init、IRQ 磁盘等待、睡眠锁、ext2 卷锁及 ShellBridge 命令线程：`node 'Source Code/tests/host/test-disk-waits.js' <本轮 ShellBridge 目录> <同源码普通目录>`，4 项，先 `--list`。可用 `--case=<名称>` 精确选择，预览与运行使用同一选择。并发提交含计算竞争；设备等待用例含超过 1 秒的完成延迟、保存途中终止无伪 I/O 错误、等待者取消、保存期间句柄读取/枚举、修改阻塞、暂存关闭后新对象保持独立及输出失效；另覆盖故障隔离、无盘及命令缓冲归属。锁交接由普通启动的真实内核双等待者自检验证。
调度唤醒优先队列变化：process/completion-waits/pipe-waits/terminal-waits/shell-waits 38、task-queues 6、boot 1、disk-waits 的 concurrent-snapshot 1，共 46。
磁盘/锁/卷及用户缓冲重验变化：disk-waits 4、kernel-sleep 3、process 8、persistence 4、files 2、reclaim 9、isolation 4、shell-waits 4、anonymous 7、普通 boot 1，共 46；按本次实际影响选择，不与其他重叠组合叠加。


运行时卷发现/身份选择、区间归属（`vfs/volume.h/cpp`）选 `node 'Source Code/tests/host/test-vfs.js' selection`，4项，先加 `--list`；旧来源/范围适配变化加 `regression.ps1 -Suite persistence` 4项，VM映射/身份/helper变化加 `test-vm-config.js` 4项。真实MBR/裸卷界限和选择器使用同一C++，工具断言使用vm-volumes.js；脚本probe不代表真实ext2。新增单元的编译由同一persistence构建覆盖；不改块层则不追加block。只有实际改变普通启动新卷初始化/系统调用才追加对应启动/接口项；真实卷隔离使用 ext2-system/matrix 入口。

大硬盘与首次建盘选 `node "Source Code/tests/host/ext2-system/large-disk.js" <ShellBridge 目录>`，先 --list，4 项。使用独立稀疏盘、WSL Debian 与 QEMU，检查边界分区、整盘、首次创建和旧盘扩容。

有界块设备/卷视图（`fs/block_device.h/cpp`、`disk_limits.h`）选 `node 'Source Code/tests/host/test-vfs.js' block`，6 项，先加 `--list`；见 [专项说明](host/vfs/README.md)。编译实际卷实现与 ATA 适配，仅替换单扇区设备回调；覆盖 u64 几何/范围/溢出、LBA28/48 选择、逻辑扇区拒绝、超过 32 位的扇区、批次/对齐/只读及错误/部分确认。新增内核单元做 BuildOnly；只增加未初始化的卷接口、提取同值驱动常量时不追加启动/提交。实际修改启动初始化、卷筛选或保存/恢复时，再分别按启动/persistence 行追加，不用宿主脚本声称已验证真实 PIO 时序或 ext2。

新 VFS 用户态文件助手（`user/platform/include/fs_client.h`）选 `node 'Source Code/tests/host/test-vfs.js' client`，3 项，先 `--list`；覆盖原始路径/显示/引用、跨128项共同前缀、会话缓冲复用及失败保持编辑/cwd。SDK 传输或 SDK/client 共享夹具变化加 sdk 5；目录协议变化加 dirabi 3。只改新助手不追加普通 Shell 等待/命令回归；实际接入 pvsh/gcmd/console_host 后按相应行追加。共享头导致普通程序重编译时做 BuildOnly；不以宿主故障注入代替真实 OOM/控制台/磁盘，调用点及成组容量见 [fs-client.md](../docs/fs-client.md)。

新 VFS 文件 v2/SDK、大小选路和宽字段 codec（`vfs/abi.h/cpp`、api.h、user/platform/include/file_v2.h、sdk.h）选 `node 'Source Code/tests/host/test-vfs.js' sdk`，5 项，先 `--list`；见 [专项说明](host/vfs/README.md)。含真实 sdk.h 的 i386 编译及正式 codec/执行器/SDK 的宿主传输。后端元数据/commit 契约变化加 reference 6，范围或 stage 分派变化加 range 6，准备/输出规则变化加 prepare 3，路径界限检查变化加 path 4。新增内核单元做 BuildOnly；原 legacy 分派/调用者未切换时不追加 files/policy 或启动，宿主传输不能代替真实syscall/uaccess/磁盘验证。

新 VFS 目录 v2 ABI/编码/解码/有界续读（`vfs/directory.h/cpp`、api.h、user/platform/include/directory_v2.h）选 `node 'Source Code/tests/host/test-vfs.js' dirabi`，3 项，先 `--list`；见 [专项说明](host/vfs/README.md)。含生产声明/SDK 的 i386 编译断言，不验证真实 ext2。BackendOps/引用契约变化加 reference 6，请求分派/输出准备接入变化加 prepare 3，打开内容/适配夹具变化加 cleanup 3；不改旧 syscall/用户调用者时不追加 legacy files/policy。新增内核单元做 BuildOnly；实际初始化变化才加普通启动。

新 VFS 打开内容、逻辑关闭与预算释放（`src32/vfs/open_file.h/cpp`）选 `node 'Source Code/tests/host/test-vfs.js' cleanup`，3 项，先 `--list`；见 [专项说明](host/vfs/README.md)。实际修改原 filesys/Object 的通知/清理/完成发布时才追加 files/policy 4、cleanup 系统专项 4 和 process 8；本内部接口不触发这些追加。结果预留/借用适配变化加 prepare 3，既有授权逻辑变化加 authority 3。新增内核单元做 BuildOnly，实际启动初始化变化才加普通启动。

新 VFS 请求准备/执行、输入快照及输出重新准备（`src32/vfs/request.h/cpp`）选 `node 'Source Code/tests/host/test-vfs.js' prepare`，3 项，先 `--list`；见 [专项说明](host/vfs/README.md)。覆盖全部内部请求类别及其准备故障点，不声称验证真实页表 OOM。新增内核单元做 BuildOnly；纯执行器不追加 legacy files/persistence。只有实际改动原 Object、syscall 或 uaccess 接入时，按对应模块追加；授权转交的新辅助接口由本专项覆盖，已有委派/可信来源逻辑变化再加 authority 3 项。

新 VFS 节点、挂载、后端操作表及观察引用（`src32/vfs/mount.cpp / node.cpp / observation.cpp`）选 `node 'Source Code/tests/host/test-vfs.js' reference`，6 项，先加 `--list`；见 [专项说明](host/vfs/README.md)。直接编译正式实现，覆盖别名、保活/重载、失败回滚、耗尽、观察转交和冲突；不运行 legacy files/persistence。新增内核编译单元做 `dev.ps1 -BuildOnly`；仅进入初始化/启动路径时追加普通启动 1 项。

新 VFS 路径、固定挂载拓扑及目录修改前检查（`src32/vfs/path.cpp / mount.cpp`）选 `node 'Source Code/tests/host/test-vfs.js' path`，4 项，先加 `--list`。挂载/引用生命周期或 BackendOps 同时变化时追加 reference 6 项；只改 walker 不默认追加。新增内核单元做 BuildOnly，实际初始化变化才追加普通启动 1 项；不通过旧 files/persistence 验证新核心。

新 VFS 范围 I/O、create/remove/rename/truncate、stage/publish/commit（`src32/vfs/io.cpp`）选 `node 'Source Code/tests/host/test-vfs.js' range`，6 项，先加 `--list`。后端/节点保活/观察契约变化加 reference 6，目录修改检查或路径接入变化加 path 4；按实际修改选，不默认全跑。组 ID、构建与报告见同一专项说明，新增编译单元/启动的追加规则同上。

新 VFS 目录授权、FS_* 委派与可信来源（`src32/vfs/authority.h/cpp`）选 `node 'Source Code/tests/host/test-vfs.js' authority`，3 项，先 `--list`；见 [专项说明](host/vfs/README.md)。现有 handle/object 授权接入变化加 `files,policy` 共 4 项；交互委派变化再加 interactive 1 项。沿用统一入口先 -List，不因新头文件全跑旧模块。新增内核单元用本轮系统专项的构建验证；无系统专项时做 BuildOnly。对象生命周期/完成发布实际变化才追加 cleanup/process，不因借用视图新增而追加。

统一分批清理与访问门禁（`serviceCleanup / serviceTransactions`）选 `node 'Source Code/tests/host/test-cleanup.js' '<ShellBridge 构建目录>'`，4 项，先 `--list`。覆盖密集/稀疏 PTE 与嵌套对象先于完成发布、门禁内通知/原绝对期限、丢弃准备取消及提交中退出。其他地址空间持续派发，QMP 只读核对门禁内输出字节。范围事务（`mm/range.cpp`）另选 `test-ranges.js` 2 项，覆盖真实改权中的门禁通知/原期限、准备失败回滚，以及 PTE/VMA 替换中退出接管；修改范围 syscall 时按表追加 mprotect/e1/e2。

地址空间所有权与空洞搜索（`AddressSpace / vma_find_gap`）变更选 anonymous 7、e2 6 及普通启动 1。anonymous 覆盖首选区耗尽后的正常回退、触页/uaccess、改权/解除、丢弃重建和全部 worker 栈槽重建；e2 验证空洞复用。映像布局变化再加 images 7，SDK 堆边界变化加 heap 7。

共享内存维护预算与候选索引（`MaintenanceBudget / selectPurge / refreshReclaim`）选 `node 'Source Code/tests/host/test-maintenance.js' '<ShellBridge 构建目录>'`，4 项，先 `--list`。覆盖稀疏页表跳过、其他 VMA 持续缺页、高低池公平与失效候选轮转；密集提交/清理由 `test-cleanup.js` 覆盖。普通启动自检核对 present/low 计数、最后 PTE 归还和元数据所有权。普通切片 64 单位，单次不可分割 AVL 更新按高度从共享 256 单位预留并立即让出；统计 maxUnits 不得超过 256。

对象等待中的用户缓冲区 OOM（`recoverUserPage / observeMemoryWait / waitCondition`）另有稳定专项：`node 'Source Code/tests/host/test-memory-waits.js' '<ShellBridge 构建目录>'`，13 项，先以 `--list` 预览。覆盖首次 prepare、low-only 页表 OOM、通知后 OOM 的票据交接、原绝对期限、保留副本时关闭原句柄、对端关闭、进程退出和缓冲区解除映射后归还预留、完成记录、join 消费者、终端请求快照，以及目录读取和进程启动的双缓冲重验。解除映射后被拒绝的管道读取须保留已排队的字节。

命令均从仓库根目录的 PowerShell 执行。组合套件用逗号，例如 `.\regression.ps1 -Suite 'files,persistence'`；运行前对同一选择加 `-List`。

| 模块 / 修改范围 | 默认命令与参考数量 | 仅在这些改动时追加 |
| --- | --- | --- |
| 开机文字控制台、ASCII 键盘和 Shell 前端 | 普通 `dev.ps1 -BuildOnly` 后运行 `node 'Source Code/tests/host/test-console.js' <构建目录>`；9 项，`--list` 预览 | 自动保存变化加同入口 `--persistence`（3 项，支持 `--list --persistence`）及 files / persistence；键盘滚屏或行编辑显示变化加 `test-terminal-model.cpp` / `test-line-model.cpp` 宿主模型；设备授权改动追加 policy；会话等待变化加 shell-waits |
| 引导、镜像、ext2 系统卷 | `.\dev.ps1 -BuildOnly`，再 `node 'Source Code/tests/host/test-boot.js' '<本次普通构建目录>'`；1 项 | 涉及用户态启动/隔离时追加相应进程或内存专项 |
| 匿名映射与懒分配；`anon_map/unmap` | 下方内存命令的 `anonymous`；7 项 | 映像、高页或线程栈布局变化时追加 `images` |
| 用户态 slab 分配器；`user/platform/runtime/heap.h` | `node 'Source Code/tests/host/test-user-heap.js'`；20 项，先 `--list` 预览 | 影响真实映射、回收或 SDK 可见行为时追加 `heap`，7 项 |
| SDK 堆入口及堆锁；`user/platform/runtime/runtime.cpp / user/platform/include/sdk.h` | `node 'Source Code/tests/host/test-memory.js' heap '<ShellBridge 构建目录>'`；7 项，先 `heap --list` 预览 | 运行时入口、初始化或共享同步机制变化加 process 8 项及普通启动 1 项；匿名边界夹具改动选 anonymous 7 项，宽映像堆探针改动选 images 7 项 |
| 匿名映射返回约定；`SYS_ANON_MAP / AnonMapStatus` | `heap` 7 项，构建时检查高位地址和错误区间边界 | 管道、终端、完成记录和线程等待探针都经此接口取得缓冲区；返回约定变化时追加 `pipe-waits,terminal-waits,completion-waits` 26 项和 `thread-waits` 8 项，共 41 项 |
| 匿名映射保护与片段身份；`startRange / range_step` | `mprotect` 6 项覆盖整区权限与缺页重试，`e1` 6 项覆盖范围改权、合并和分配身份 | 分配或释放变化加 `anonymous`，可丢弃条件或回收路径变化加 `purgeable` 或 `reclaim` |
| 匿名范围解除映射；`startRange / range_step` | `e2` 6 项，覆盖配额、空洞复用、定向分配失败和阻塞读输出缓冲区重校验 | 影响匿名预留或释放时加 `anonymous`，修改 syscall 准入时加 `policy` |
| 显式匿名分配身份、预留/驻留配额；`VmAllocation / AddressPolicy` | `e1` 和 `e2` 各 6 项，覆盖分配身份、默认配额与空洞复用；匿名 ABI 边界选 `anonymous` 7 项 | 范围事务路径变化加 `test-ranges.js` 2 项（先 `--list`）；SDK 请求上界变化加 heap 7 项 |
| 高地址匿名窗口及页表边界；`USER_DYNAMIC_BASE / USER_END / KMAP_BASE` | `images` 7 项、`anonymous` 7 项、`heap` 7 项、`e1` 和 `e2` 各 6 项、`reclaim` 9 项、`pools` 5 项、普通启动 1 项，共 48 项 | 核对匿名区可用容量、稀疏驻留、跨 PDE 与 KMAP 边界、高地址堆及落页失败回滚 |
| 物理页、页表、高页、ELF、用户栈；`page_* / paging_*` | 下方内存命令的 `images`；7 项，覆盖 4 GiB 和 2 GiB，含 32 MiB BSS 稀疏驻留、ELF poltest 栈回收与复用 | 涉及匿名映射/OOM 时加 `anonymous`；启动页表/物理池初始化变化时加普通启动检查 |
| E820 对齐/重叠、地址溢出、uaccess 复制契约 | `node 'Source Code/tests/host/test-mm-boundaries.js'`；10 项，`--list` 预览 | 替代页表与分配边界的宿主检查；系统路径仍按下列 images / anonymous 及追加条件选测 |
| 用户缓冲区；`uaccess_*` | `anonymous`；7 项，含跨页文件/管道 I/O | 文件、管道或终端系统调用校验路径变化时，加对应 `files` 或 `terminal`，两者都含坏指针检查；新的非法指针边界补进对应套件 |
| VMA 权限与匿名驻留统计；`uaccess_prepare / range_step` | `test-mm-boundaries.js` 10 项、`anonymous` 7 项、`e1` 和 `e2` 各 6 项、`files,policy` 4 项 | 跨 VMA 的映像、参数页及 PDE 探针变化时加 `images` 7 项，共 40 项 |
| ELF 头和加载兼容性；`xqtb::validate / launch_policy / user/platform/runtime/elf/linker.ld` | `images` 7 项、`process,policy` 10 项及普通启动 1 项 | process 现有 Ring 3 用例先运行独立 ELF 副本，再修改 Note，验证不支持的 ABI 被拒绝和资源对账 |
| 调度、进程/线程退出、故障回收；`task::step / serviceCleanup / entry.asm` | `.\regression.ps1 -Suite process`；8 项 | 完成通知/等待器变化加 `completion-waits`；管道/终端唤醒变化只加相应等待专项 |
| 系统调用策略、权限、句柄授权；`launch_policy / syscall / object` | `.\regression.ps1 -Suite policy`；2 项 | 对象生命周期变化加受影响对象的套件；线程/进程资源变化加 `process` |
| 内存回收优先级；`launch_policy / SYS_RECLAIM_SCORE / terminalForeground` | `.\regression.ps1 -Suite 'process,policy,shell-waits'`；14 项 | 进程启动与回收 8 项、评分 ABI/权限及 managed run 初始分 2 项、前台交接 4 项。另加普通启动 1 项，验证 conhost 与 pvsh 的评分，共 15 项 |
| 物理页水位、回收待办和显式内存恢复；`page_watermark / reclaimLowest / task/memory.cpp` | `node 'Source Code/tests/host/test-memory.js' reclaim '<ShellBridge 构建目录>'`；9 项，先用 `reclaim --list` 预览 | 水位初始化和匿名落页接入加 `images` 7 项、`anonymous` 7 项；预留及定向回收加 `pools` 5、`purgeable` 5；进程回收及空闲决策变化加 `process` 8、`shell-waits` 4、普通启动 1。reclaim 用例覆盖 low-only 页表 OOM、持续失败上限、并发进程、同页线程竞争和取消归还。对象等待衔接按受影响对象另选 memory-waits 和相应等待专项 |
| 双池页计数、水位、低端兜底与迁移；`page_watermark_low / page_watermark_high / page_alloc / paging_user_migrate_low` | `node 'Source Code/tests/host/test-memory.js' pools '<ShellBridge 构建目录>'`；5 项，先用 `pools --list` 预览 | 启动发布、落页策略或 PTE 迁移变化加 `images` 7 项、`anonymous` 7 项及普通启动 1 项。回收和丢弃变化加 `reclaim` 9 项、`purgeable` 5 项。宿主核对迁移前后的 PFN、PTE 和分池净变化，客户机核对数据及后续访问 |
| 分池丢弃、低端进程选择与延后释放；`reclaimLow / selectPurge / reclaimLowest` | `pools` 5 项、`reclaim` 9 项和 `purgeable` 5 项 | 现有双池用例覆盖页表独占与共享的收益、分池排序及高端解锁重登记。调度接入加 `process,shell-waits` 12 项与普通启动 1 项，共 32 项。匿名落页通知或失败重试变化加 `anonymous` 7 项，通用用户页计数或加载回滚变化加 `images` 7 项 |
| 进程组继承与回收；`createProcess / terminal::prepareCreate / reclaimLowest` | `.\regression.ps1 -Suite 'process,cli,shell-waits'`；13 项，共用本次镜像执行 `test-memory.js reclaim` 9 项 | 进程生命周期 8 项、显式管道子进程 1 项、交互组继承与结果交付 4 项、回收专项 9 项、普通启动 1 项，共 23 项 |
| 可丢弃匿名内存；`SYS_ANON_PURGEABLE / SYS_ANON_LOCK / SYS_ANON_UNLOCK / purgeOneRegion` | `node 'Source Code/tests/host/test-memory.js' purgeable '<ShellBridge 构建目录>'`；5 项，先用 `purgeable --list` 预览 | 匿名落页、解除映射和失效重建加 `anonymous` 7 项；水位回收及空闲待办变化加 `reclaim` 9 项、`process` 8 项、`shell-waits` 4 项；普通启动 1 项，共 34 项 |
| 手动复位 Event、阻塞等待、Set/Reset/Close | `node 'Source Code/tests/host/test-event-waits.js' '<ShellBridge 构建目录>'`；8 项，先 `--list` | 调度/等待接入加 process 8；ABI/授权变化加 policy 2；SDK/启动能力位变化加普通启动 1。广播用例记录全局与用户调度，要求等待中连续至少 15 tick 用户调度为零、整次探针用户调度少于 20。Event 独立专项不自动加入 core，复用同次构建、共享 VM 工具和私有盘 |
| 线程传参、返回、join/detach 与 TID | `node 'Source Code/tests/host/test-thread-waits.js' '<ShellBridge 构建目录>'`；8 项，先 `--list` | 创建/退出接入加 process 8；用户栈变化加 images 7；新 ABI/授权加 policy 2；公共等待撤销增加 join 占用清理时加 Event 8、completion-waits 6；普通启动 1。线程模式由 probe.xqtb（XQTB）运行，独立专项不自动加入 core |
| PID 槽位/代数、陈旧标识、Object/cookie/TID 寿命 | `node 'Source Code/tests/host/test-pids.js' '<ShellBridge 构建目录>'`；8 项；`node 'Source Code/tests/host/test-identifiers.js'`；6 项；均先 `--list` | 进程资源变化加 process 8、历史完成记录加 completion 5、终端归属查找加 interactive 1、句柄代数/选槽变化加 policy 2、Event 8、线程 8；普通启动 1，共 47 项。独立专项不自动加入 core。真实负载消耗写入 PID 专项 shell-report 的 identifierAudit；耗尽边界用同一分配器的缩小范围及 ShellBridge 启动自检，不能在运行中重置用户编号 |
| 完成记录、取消、观察者 | `.\regression.ps1 -Suite completion`；5 项 | 阻塞/超时/唤醒变化加 `completion-waits`；6 项 |
| 文件对象、目录授权、VFS 版本与发布 | `.\regression.ps1 -Suite files`；2 项，含自有冷启动 | 提交、Sync、磁盘快照或恢复变化加 `persistence`；4 项；故障注入路径另选针对性边界 |
| 存储快照、磁盘持久化与恢复 | `.\regression.ps1 -Suite persistence`；4 项 | 发布/目录/文件语义变化加 `files`；额外存储故障检查按具体路径选择，不自动跑 50 项 infrastructure |
| 定向文件流、位置共享、追加和交付 | `node 'Source Code/tests/host/test-file-streams.js' '<ShellBridge 构建目录>'` 7 项，先 `--list` | 私有 ext2 夹具，覆盖输出页改权、共享读者、阻塞 OOM、取消、ATA 前缀、回收、文件与管道连通及 Run 双路排空。绑定/分发改动加 files,policy,pipes,process 13、create 4、VFS prepare 和 cleanup 各 3、test-cleanup 4、disk-waits 4、普通 boot 1，共 39。公共 deferMemory 条件变化另按独立步骤选 memory-waits 13 |
| 管道容量对照 | `node 'Source Code/tests/host/test-pipe-capacity.js' '<ShellBridge 构建目录>'` 3 项，先 `--list` | 独占运行，双端、慢读、八段链各比较 3 种容量和 2 种请求，每格 3 次。查看构建目录 pipe-capacity-measurements.md 和同名 JSON。计时不设通过门槛。通用流入口配 terminal,terminal-waits,pipes,pipe-waits,shell-waits 共 26 项 |
| 管道 IPC、标准流；`pipe / transfer_pipe` | `.\regression.ps1 -Suite pipes`；1 项 | 阻塞、关闭、超时或等待缓冲区变化加 `pipe-waits`；9 项 |
| edit 编辑器 | `node 'Source Code/tests/host/test-editor.js'` 16 项、普通 test-console.js --edit 11 项，先 --list | 编辑器保存加 ShellBridge test-edit-commit.js 1，共享发布或故障驱动变化另加 test-tee-commit.js 1（先 --list）、shell-commands 2、files 2、persistence 4。镜像接入加 image 8、boot 1、shell-commands 2、test-pvsh.js 2、--namespace 4 |
| 全屏终端 SDK、前台交接，user/platform/include/terminal_sdk.h | terminal 1 项含故障注入与真实会话，普通 BuildOnly 后 `node 'Source Code/tests/host/test-console.js' <构建目录> --sdk` 7 项，先 `--list --sdk` | 私盘探针 tests/guest/screen_qa.cpp，等待变化按下两行追加，交接加 test-jobs.js 5、普通 --jobs 4、--lists 4 |
| 终端 IPC / 字节会话后端 | `.\regression.ps1 -Suite terminal`；1 项 | 阻塞读取、控制者关闭或唤醒变化加 `terminal-waits`；11 项 |
| 终端组合输入和阻塞输出；`TERM_WAIT_INPUT / TerminalWaitInput / StreamWriteBlocking` | `.\regression.ps1 -Suite terminal-waits`；11 项 | Shell/SDK 调用变化加 `shell-waits` 4 项，涉及键盘、前台或分页加普通控制台 9 项。共享等待变化按受影响对象选测 |
| 控制台阻塞与 Shell 编辑确认；`SYS_CONSOLE Wait / TERM_EDIT_BLOCK` | 普通控制台 9 项 | Shell 收帧或代理握手变化加 `shell-waits` 4 项，授权变化加 `policy` 2 项，共用终端队列变化加 `terminal-waits` 11 项 |
| 公共等待机制；`waitCondition` | 按受影响对象选择 `completion-waits` / `pipe-waits` / `terminal-waits` | 确认影响所有对象时组合三项，共 26 项；涉及 Shell/SDK 等待再加 `shell-waits`，不得带入其他无关套件 |
| 宿主 CLI / 标准输入输出 | `.\regression.ps1 -Suite cli`；1 项 | SCS2 帧、租约、取消、实时管道或宿主协议变化加 `managed-cli`；12 项 |
| Shell / SDK 阻塞等待 | `.\regression.ps1 -Suite shell-waits`；4 项 | 影响具体管道或终端等待 API 时追加对应等待专项；纯命令语法另按其解析器/命令选择，按 shell-commands 2 项选择 |
| `sleep` 时限及取消 | `shell-waits` 4 项覆盖零时长、分段到期与阻塞观测 | 实际键盘取消或前台恢复变化选普通控制台 9 项 |
| 进程目录继承与路径接口 | test-vfs.js path 4、prepare 3、authority 3、concurrency 12，先 --list | 布局变更加 test-process.js create 4。真实提示符、线程与孙进程选 shell-waits 4。优先用 shell-commands 2 的本轮目录执行 lifecycle.js cold 2 核对父先退出和跨重启提交。独立 ext2-system/vm.js 2 是同一组用例，两者只选一个。控制台与保存按下表分步选测 |
| 根 Shell 直接创建 / 会话所有权 | `.\regression.ps1 -Suite interactive`；1 项 | Shell 结果交付变化加 `shell-waits`；控制者/终端生命周期变化加 `terminal-waits` |
| 系统只读快照、uptime、free | policy 2、rtc-driver 1（含 KiB 边界）、shell-commands 2、普通 test-boot.js 1 和 test-console.js --pipeline 5，共 11 项 | policy 核对两种策略、旧布局、跨页与受控触页。真实 pvsh 核对两次时间及内存守恒，普通镜像验证管道。 |
| RTC 采样、解码、缓存、date 与计时换算 | `.\regression.ps1 -Suite rtc-driver`；1 项 | date 接入选 shell-commands 2、policy 2、普通 test-console.js --pipeline 5。PIT 进位加 process 8、普通 test-boot.js 1，共 19 项。回绕用局部样本 |
| 测试计划、ID、去重或数量限制 | `node 'Source Code/tests/host/test-regression-plan.js'`；12 项，先 --list，按本轮 plan-report.json 取摘要 | 报告选择变化加 `test-report-summary.js --group selections`；4 项；报告文件读取变化加 `io` 组，12 项；报告契约变化选 `contracts` 组，18 项 |
| 键盘扫描码解码与满环、计数绕回、丢键后修饰键恢复、背压下 Ctrl+Z 与 CAPTURE | `node 'Source Code/verify-system.js'`；1 个宿主程序 | 无需启动镜像；不启动 VM |

`dev.ps1 -VerifyOnly` 运行 `process` 套件（8 项）。`verify-system.js` 运行宿主键盘检查。

共享调度器/内存等底层机制确实影响多个接口时，应按实际影响追加，不能为少跑而漏掉必要边界。表中没有给出小入口的解析器、日志或存储故障检查，应先找到对应宿主测试或建立小专项，不以 `-Full` 代替选测。

task 子系统内部结构变化按实际接口选测：process 8 项、policy 2 项；Thread 等待成员变化追加 shell-waits 4 项，普通启动 1 项。IRQ 嵌套恢复由启动自检覆盖；契约见 [task-subsystem.md](../docs/task-subsystem.md)。

每线程内核栈大小或生命周期变化选 process 8 项、thread-waits 8 项、images 7 项和普通启动 1 项。启动自检覆盖 8 KiB 栈和未映射保护页、共享内核 PTE、槽耗尽与复用、分池页数及回收。低端回收估算变化选 pools 5 项。双重故障任务门、保护页溢出或诊断变化选 `node 'Source Code/tests/host/test-kernel-stack.js' '<ShellBridge 构建目录>'` 1 项，先以 `--list` 预览。该专项使用独立 VM 并验证诊断后 CPU 停机。普通与 ShellBridge 构建都检查 6 KiB 栈预算。

仅变更 VMA 区间树（`mm/vma.cpp`）时选普通启动 1 项。启动自检覆盖区间边界、插入和删除后的 AVL 不变量、节点身份及资源归还，现有 `boot.ordinary` 断言自检标记。

匿名 first-fit 选址变更选 `anonymous` 7 项及 `e2` 6 项，验证未驻留预留及部分解除映射后的空洞复用。宽映像避让与跨 PDE 探针变更加 `images` 7 项，调整选址与水位检查顺序时加 `reclaim` 9 项。选址算法的窗口边界由普通启动自检覆盖。

加载器或用户栈 VMA 登记变更选 `test-memory.js vma` 2 项（`vma --list`），检查映像登记失败回滚及工作线程栈登记失败后的槽位复用。映像或栈布局变化时按表选 `images` 或 `thread-waits`。

主栈或工作栈布局、线程创建/退出与系统调用准入同时变更时，选 `thread-waits` 8 项、`process,policy` 10 项、`images` 7 项、`vma` 2 项和普通启动 1 项，共 28 项。工作栈专项从线程入口 ESP 推导栈界限，覆盖 Guard 缺页、未领取记录时的地址复用，以及 Guard/Stack 登记、部分数据页和线程发布前失败后在同一进程内的资源对账。

Ring 3 栈探测编译选项变更时，选 `thread-waits` 8 项、`process,shell-waits` 12 项和普通控制台 9 项，共 29 项。线程专项覆盖现有 Guard 缺页和资源回收。用相同编译参数反汇编栈容量内的固定帧和动态分配样例，核对 4 KiB 步进和探测指令，并检查 freestanding 链接。ELF 代码/数据分界或内存映像边界变化时，加 `images` 7 项。

物理页 buddy 分配器、slab 缓存或内核通用堆（kmalloc/kfree）核心变化，选 process 8 项、images 7 项、anonymous 7 项及普通启动 1 项，共 23 项。启动自检覆盖 buddy 位压缩元数据、连续页分配、跨分配误释放和子段释放拒绝、守护页与空闲链一致性；images 核对 E820 和 8 字节/PFN 元数据预算。普通启动和 process 启动用例核对 slab（大小类、跨页扩容、对象隔离、非法/重复释放、空页归还）及堆自检标记（大小类边界、清零、多页释放、页归属拒绝、页计数恢复）。调用模块改换分配接口时按对应模块选测。

调度/主循环空闲决策变化选 process 8 项、shell-waits 4 项、普通启动 1 项；后台待办查询涉及 RTC 时加 rtc-driver 1 项。process 的启动/抢占用例包含就绪/到期状态自检、实际 idle_halt 的 `sti; hlt; ret` 字节、`probe.xqtb /schedule` 主动让出/有限睡眠/竞争读重试，以及有界候选和空闲统计检查。`task_schedule_stats` 仅供宿主观察，不是用户 ABI。

后台终端用 `test-job-events.js <ShellBridge 目录> --background` 和 `test-console.js <普通目录> --background` 各 1 项，先 --list --background，覆盖后台读与改模式、输入隔离、编辑重画与持续输出。

作业表、Ctrl+Z 和等待任意结果用 `node "Source Code/tests/host/test-job-events.js" <ShellBridge 目录>`，先 --list，4 项。覆盖按键、单次暂停通知、组长先退出、多进程占满对象池、作业与完成记录耗尽、释放后重建和子进程等待。

作业暂停与返回用户态边界用 `node "Source Code/tests/host/test-job-stop.js" <ShellBridge 目录>`，先 --list，6 项。覆盖计算和阻塞、文件写入、新成员、退出回收、睡眠期限与范围事务。

就绪、对象等待或定时队列的公共路径变更时，选 `process,completion-waits,pipe-waits,terminal-waits,shell-waits`，共 38 项；普通启动追加 1 项。真实集合算法另运行 `node 'Source Code/tests/host/test-task-queues.js'`（6 项，先 `--list`）：96 节点 FIFO/撤销、定时堆容量/取消、tick 回绕/同期限次序、移除重插。启动自检覆盖对象代数复用、重复通知及到期优先；`probe.xqtb /schedule` 覆盖通知后条件失效重试和剩余数据交接。宿主统计布局为 68 字节，含目标队列遍历、有限唤醒、广播和定时到期计数，不是用户 ABI。

## VM 配置基线

开发、发行与普通/接口验收默认 4096 MiB RAM、单核；QMP 报告实际配置。`images` 另起 2048 MiB VM 验证高页和栈复用，`pools` 另起 1012 MiB VM 验证纯低端兜底。
`node 'Source Code/tests/host/test-vm-config.js' --list` 预览，去掉 --list 执行 4 项配置宿主检查；仅 VM 参数/身份验证变化时运行，不默认追加全部基础设施测试。
OOM 探针使用 ShellBridge 内限定只读节点与页目录的映像/页表/匿名页失败注入，退出或启动失败时清理；不耗尽整台 VM。

## 内存专项：只构建一次 ShellBridge 镜像

没有身份匹配的本次构建时先执行下面第一行；已有匹配构建就直接复用。`-BuildOnly` 不运行任何测试，不能与 `-Suite`、`-List` 或 `-Full` 同用。

```powershell
.\regression.ps1 -BuildOnly
$build = '<上一步输出的 ShellBridge 构建目录>'
node 'Source Code/tests/host/test-memory.js' anonymous --list
node 'Source Code/tests/host/test-memory.js' anonymous $build
```

高页/ELF 改用 `images`，水位回收使用 `reclaim`，可丢弃页使用 `purgeable`，双池水位和低端兜底使用 `pools`。按表中实际受影响的范围组合模式，不默认连续运行。普通启动检查使用 `dev.ps1 -BuildOnly` 的普通镜像。

## 临时测试与收尾

临时测试放在 `tests/development/<模块>/<功能>/`，先在 [INDEX.md](development/INDEX.md) 登记模块、命令、用例数和启用条件；AI 仅查看当前功能对应条目。只有当前功能开发或明确的缺陷调查才执行，不自动加入稳定注册表。阶段/功能完成时必须逐项决定：提升为稳定契约、合并重复、迁入压力专项或删除临时验证，并清理登记。具体规则见 [README.md](development/README.md)。

## 任务、会话与调度专项

以下均为稳定专项，先用同一选项加 `--list` 预览，再传本轮构建目录；不自动并入统一 core。生产契约见 docs/task-subsystem.md、process-management.md、job-control.md，历史阶段记录不作为选测入口。

| 修改范围 | 独立入口与独有覆盖 | 相关组合 |
| --- | --- | --- |
| 原地睡眠、终止解栈、IRQ | `test-kernel-sleep.js` 3项：六类睡眠解栈、同组先撤销后关闭、`/schedule-irq` 长系统调用期间IRQ前进 | 解栈/回收衔接：process8、reclaim9、pools5、purgeable5、maintenance4、kernel-sleep3、memory-waits13、boot1，共48 |
| 全局线程、动态栈与Join | thread-waits原8个ID覆盖64进程记录/1024全局槽、同值句柄/TID碰撞、栈复用及失败恢复；identifiers核对缩小范围的耗尽边界，pids核对实际身份消耗 | 创建/栈：thread-waits8、images7、anonymous7、heap7、memory-waits13、kernel-sleep3、disk-waits4，共49。身份/准入：pids8、identifiers6、process8、policy2、vma2、boot1，共27；按本次实际范围选一组合 |
| 门禁安全点、实际周期扣账、慢设备回收 | `test-task-liveness.js` 5项：保存/门禁取消12轮、无关保存、八线程公平、大快照调度、慢设备宽限 | thread-waits8、kernel-sleep3、disk-waits4、memory-waits13、ranges2、maintenance4、process8、boot1、liveness5，共48；性能相关用例独占运行 |
| 工作栈按需驻留与回收 | `test-stack-memory.js` 4项：63个最大虚拟栈、实际触页、低水位准入、触页OOM与实际驻留评分 | images7、anonymous7、vma2、reclaim9、pools5、vm-config4、thread-waits8、stack-memory4、boot1，共47 |
| 动态参数、环境与 Shell 启动 | `test-process.js create` 4 项覆盖新旧布局、回滚、跨页向量和并发环境。普通构建另用 `node 'Source Code/tests/host/test-console.js' '<普通目录>' --startup` 1 项，先用 `--list --startup`，私有启动镜像加入 hello | 仅调整参数校验或环境探针时选 create4，仅调整变量展开时选 shell-commands2，普通镜像启动夹具选 --startup 1。跨层变动分步选测，同一构建去重。内核布局选 create4、process8、images7、vma2、anonymous7、cleanup4、managed-cli12、interactive1、boot1，共46。SDK 入口选 create4、heap7、process8、images7、cli1、managed-cli12、shell-waits4、completion5、boot1，共49。Shell 选 shell-commands2、shell-waits4、interactive1、policy2、console9、console --startup 1、boot1，共20 |
| 通用创建、管理、执行授权与会话缓冲 | `test-process.js management` 9项、`create`4项；宿主输出管道由managed-cli验证，guest cli验证显式管道/完成记录 | 管理/记账：process8、interactive1、shell-waits4、console9、reclaim9、boot1、stack-memory4、management9，共45。创建/授权：files2、VFS authority3、terminal1、terminal-waits11、interactive1、shell-waits4、console9、boot1、create4，共36 |
| 作业组、输入模式与整组取消（含直接作业停放、挂断和整组等待，创建结构边界及取消另见 create） | `test-jobs.js` 5项：取消、原始Ctrl+C、组长先退、多成员输入、慢磁盘/卷锁解栈 | process8、shell-waits4、console9、terminal-waits11、interactive1、reclaim9、boot1、jobs5，共48；模式ABI变化加terminal1，共49 |
| 反馈级别、参数布局和唤醒延迟 | `test-scheduling.js` 2项：字段/旧前缀/累计降级，以及1/8/63线程下的Event和定时唤醒；`--latency`仅选后者1项 | 公共就绪/到期边界：process8、completion-waits6、pipe-waits9、terminal-waits11、shell-waits4、task-queues6、boot1，共45；反馈时序变化再加scheduling --latency1，共46 |
| 真实控制台在计算负载下回显 | `test-scheduling-console.js` 普通镜像1项；私有启动镜像替换gcmd产生63个计算线程，仅PS/2输入及VGA读取 | 控制台/字段相关变化按上表及下方组合选；不因调度实现文件改变而自动全跑 |

调度探针职责互不重复：process的`/schedule`验证等待重试/期限/让出，kernel-sleep的`/schedule-irq`验证IRQ，scheduling的`/schedule-latency`独占长取样。共享scheduler_probe.cpp或其入口改动选择process8、kernel-sleep3、scheduling2，共13；三处等待上限均120秒，不以旧报告代替新镜像。延迟在63线程下先取4次冷启动样本，再取16次Event和16次定时样本；平均≤5tick、单次≤130tick仅为本机回归阈值，非普遍3tick承诺。

门禁交错使用`mmtest-hold`固定到目标完整PID，检查持有标记后才取消或发起无关保存；不以范围操作耗时或全局退出计数推测交错。夹具仅ShellBridge、仅probe/reclaim，1000tick自动撤销，终止绕过。liveness公平性跨400tick提升周期，服务上界427tick，并检查每个工作线程进展。

工作栈OOM探针保留首选区，使新栈回退已有映像PDE，避免提前消耗目标注入。低端内核栈评分和归还由启动自检及pools的1012MiB纯低端VM核对；身份观察区分全部/内核/用户TID，主线程同样消耗编号。

## 跨模块变更的选择

仅在表中机制实际变化时使用对应组合；不把多个组合机械相加超过50项。所有系统专项复用本步镜像；源码或测试身份变化后重建。性能与延迟专项独占VM运行。

| 机制 | 选择与数量 |
| --- | --- |
| 普通范围在线程内执行/计费 | ranges2、cleanup4、anonymous7、e1/e2各6、liveness5、kernel-sleep3、memory-waits13、boot1、memory-performance2，共49；16MiB解除≤10tick，父进程检查CPU增长/降级 |
| 退出清理配额/完成发布 | process8、management9、completion-waits6、cleanup4、maintenance4、purgeable5、reclaim9、boot1、`test-memory-performance.js --cleanup`2，共48；64MiB与计算竞争≤1秒，1GiB退出期间管道往返至少保留同机基线三分之一吞吐 |
| 控制台输入/监督/输出及作业模式 | console9、`test-console.js --audit`5、scheduling-console1、jobs5、terminal1、terminal-waits11、interactive1、shell-waits4、process8、boot1，共46；私有夹具核对六次重启、满行/拒绝键、输出及交接取消 |
| 内存请求者选择/OOM完成原因 | reclaim9、pools5、memory-waits13、stack-memory4、completion5、shell-waits4、boot1、console --oom1及--oom-large-shell1，共43；普通镜像1012MiB私有VM，大Shell驻留750MiB |
| 测试会话绑定及退役前台接口 | terminal1、terminal-waits11、create4、memory-waits13、ranges2、cleanup4、kernel-sleep3、anonymous7、boot1，共46；全部通过CreateProcess绑定，前台撤销由 ContinueJob 触发，编号 3 和 12–16 只检查 S_INVALID |
| 宿主边界、日志 | uaccess 选 test-mm-boundaries.js 10；日志选 test-src32-refactor.js --group diagnostics 4，各组先 --list。旧 storage 组已退役 |

调度执行机制变化还需按受影响契约考虑management9、jobs5、ranges2、cleanup4；先按实际实施步骤划分，不将不相关全量组合拆开规避上限。managed-cli断连后切换观察窗口32tick覆盖两个最大时间片，不恢复100ms假设。控制台负载夹具仅按hash构建，不打包正式盘；显式`--baseline`只用于历史对照，不能作为当前源码验收。

A 审计修正：write 19 包含尾字节、发布状态/已写前缀、分资源 ENOSPC、逐操作 OOM、后台自动 clean 和性能上限；write-faults 8 包含逐读、逐写及 flush 失败；write-order 14 枚举生产扇区轨迹的逐写前缀和刷新窗口全部保留子集，经精确状态去重后在 Debian 检查及只读挂载。三组加 reclaim 5 共 46，按改动拆步，不追加无关套件。源身份变化后不得强行复用旧镜像。系统 cleanup 第 4 项覆盖真实进程等待磁盘时的 HLT、Critical 受害者选择与完成发布；Object 等待修改组合为 cleanup 4、completion-waits 6、reclaim 9、pools 5、kernel-sleep 3、maintenance 4、jobs 5、process 8、boot 1，共 45。

10.2 B 收尾选测：`tests/host/ext2-system/matrix.js <本轮构建>` 8 项；只读策略构建 `PAVONIS_EXT2_READONLY=1` 用 `matrix.js readonly <构建>` 2 项，`lifecycle.js cold <本轮构建>` 2 项，`lifecycle.js performance <本轮构建>` 3 项；均先把构建目录替换为 --list。performance 为显式 1280 MiB 复制基线，最长 90 分钟，保存复制 tick、镜像、完整 SHA256、冷启动及 Debian fsck 证据。非全量回归。

10.2 B 复查命令：`ext2-system/review.js <本轮 ShellBridge>` 6 项；调用者边界、特殊文件、无类型目录和 boot 写保护。ls 与共享目录迭代选 review 6（含跨页排序、单位、属性失败与预算）、test-pvsh.js 2、shell-commands 2、普通 test-console.js --pipeline 5、test-vfs.js client 3 和 dirabi 3，共 21 项。普通控制台夹具用 `test-console.js --audit/--oom/--oom-large-shell` 分别 5/1/1 项，`test-scheduling-console.js` 1 项；先 --list，性能相关独占运行。

宿主 ext2 检查变更选 `tests/host/ext2-system/host-check.js` 11 项，先 --list；Shell 提交错误提示选同目录 `commit-failure.js <本轮构建>` 1 项。数据盘检查只在明确恢复入口运行，普通正常磁盘验收禁止自动修复。

宿主恢复与屏幕诊断追加 `ext2-system/recovery.js <本轮构建>` 2 项、`test-console.js <普通本轮构建> --fallback` 1 项，均先 --list；只在停止后的私有原盘修复。

发行启动器专项：`node "Source Code/tests/host/test-release.js" <本轮普通 BuildOnly 目录>`，2 项，先 `--list`。直接运行发行 launch.ps1 的无窗口测试模式，覆盖新目录实际盘映射、中文路径非清洁盘修复及可写屏幕；使用私有目录和独立 QMP 端口。该入口必须运行真实启动器，不能由 specialty.js 的 ShellBridge VM 启动替代。

pvsh 的 `kill PID` 内建选 shell-commands 2、test-shell-chain.js 5（参数、条件链与拒绝副作用）、test-shell-redirect.js 9、test-jobs.js 5、普通启动 1 和普通 test-console.js --jobs 4（实际 PID、授权、暂停、组长先退、通知及槽位复用），共 26 项。

Shell 两位数作业号与作业控制用 `test-console.js <普通目录> --jobs` 4 项和 `--job-oom` 1 项（1012 MiB），先 --list 加对应选项。组合 shell-waits 4、shell-commands 2、普通控制台 9、process 8、persistence 4、reclaim 9、普通启动 1，共 42 项。

配置与别名选 shell-commands 2、test-shell-chain.js 5、test-shell-redirect.js 9、test-pvsh.js 常规 2 与 --colors 4、test-vfs.js client 3、普通 test-console.js --colors 5、--pipeline 5、--lists 4、--fallback 1、普通启动 1、远程 --case=commands 1，共 42 项。覆盖配置独立加载与重启、别名链和参数、兼容层、帮助补全、失败回滚与自动化隔离。

仅调整 pavofetch 启动前清屏时选普通 test-console.js --colors 5 和 --pipeline 5，共 10 项，覆盖首行、别名、重定向和管道。完整实现按下条选测。

pavofetch 选 shell-commands 2、policy 2、rtc-driver 1、普通启动 1、调度控制台 1、普通控制台 --colors 5 和 --pipeline 5、test-pvsh.js 常规 2 和 --colors 4、远程 --case=commands 1，共 24 项。覆盖双栏、亮背景、配色恢复、窄屏、CPU 清洗、文件、管道及远程捕获。改终端 SGR 时加 infrastructure 8（含终端模型），共 32 项。

普通控制台 `test-console.js <普通目录> --colors` 5 项，覆盖初始化、刷新、输入、回滚和重启。只读另选 --fallback 1 项，均先 --list。启动字符画（user/commands/shell_banner.h）改动选 shell-commands 2、本项 5、test-scheduling-console.js 1（限定启动画面可出现的颜色）和普通启动 1，共 9 项。

Shell 清屏与 pavoshell 欢迎画面改动选下方内建组合 21 项、test-pvsh.js 常规 2 和 --colors 4、普通 test-console.js 的 --colors 5、--lists 4 和 --fallback 1、test-scheduling-console.js 1、普通启动 1、远程构建 test-boot.js --remote --case=commands 1，共 40 项。各专项先用 --list 替换目录，保留同一选项。覆盖重复重画、Ctrl+L 保留编辑位置、命令链、只读启动提示与远程拒绝。

Shell 配色与编辑帧合用 `test-pvsh.js --colors` 4 项（映射、配置、词法、布局），先追加 --list。命令帮助改动用常规 `test-pvsh.js` 2 项检查目录及语法，按内容选普通控制台 --colors 5 或 --edit 11。

Shell 词法与整行检查用 `node 'Source Code/tests/host/test-pvsh.js'` 2 项（先 --list），路径、补全及遍历剪枝、取消、同名重建与深树句柄不足加 `test-vfs.js client` 3 项。接入 pvsh 时加 shell-commands 2 项和 `test-console.js <普通目录> --pipeline` 5 项（先 --list --pipeline），共 12 项。mkdir -p 与多路径修改选这 12 项，追加 files 2、persistence 4、普通 test-console.js --persistence 3，共 21 项。shell-commands 含逐路径错误、授权、补全与删除边界，普通控制台核对部分成功后的冷启动目录树。

Shell 执行专项均先用 --list 预览，入口相对 `Source Code/tests/host/`。一次 ShellBridge 构建共用以下两个私有卷专项。

- `test-shell-chain.js <ShellBridge 目录>` 5 项。条件短路、find、ls -R、grep -r、du 后序汇总与跨页文件名展开、歧义重定向和选项边界、交接取消、展示内建、管道合流、回滚复用、三个会话中九个后台作业加九段重定向链的句柄峰值及退出故障。原 test-shell-lists.js 已并入。输出 chain-handles.json，按组记录建链、放行、逐成员退出、返回提示符的池占用与清理前后快照。
- `test-shell-redirect.js <ShellBridge 目录>` 9 项。单段绑定与诊断、cat/grep/wc 多文件与跨块过滤、stat 元数据与替换身份、uniq/sort 字节分组与预算、tee 双路写入与冲突、打开顺序、head/tail 截取与提前关闭、自追加与文件输出测量、磁盘满和提交故障。输出 redirect-measurements.csv 和 tail-measurements.json。过滤命令选该组、test-pvsh.js 2、shell-commands 2、普通 `test-console.js --pipeline` 5，共 18 项。stat 路径与补全加 test-vfs.js client 3，共 21 项。grep 条件状态在过滤命令基础上加 test-shell-chain.js 5，共 23 项。
- 内建或重定向改动选上述两组、shell-commands 2、普通 `test-console.js --pipeline` 5，共 21 项。多段作业退出另选 test-jobs.js 5、普通 --chain-exit 1（前台取消与确认退出后的冷启动）。
- `test-tee-commit.js <ShellBridge 目录>` 1 项，独立私有盘在 tee 发布后注入提交失败。tee 选过滤组合 18、该专项 1，涉及作业保存责任加 test-shell-chain.js 5，涉及文件与持久化加 files 2、persistence 4，共 30 项。普通 --pipeline 含 tee 覆盖和追加后冷启动读回。
- 普通 `test-console.js <普通目录> --lists` 4 项（--list --lists），覆盖状态、编辑中后台通知与 UTF-8 显示降级、CSI 定位与 VGA 属性、cat/tee 的 ESC 文件隔离、暂停恢复、清屏、退出、补全和历史。行编辑组合普通控制台 9、--namespace 4，共 17 项。条件执行组合 test-shell-chain.js 5、shell-commands 和 shell-waits 6、test-jobs.js 5、普通 --lists 4、--pipeline 5、--jobs 4，共 29 项。

Shell 管道用上述宿主语法 2 项和控制台 5 项。组合 pipes 1、pipe-waits 9、create 4、files 2、jobs 5、shell-waits 4、shell-commands 2、普通控制台 9、普通启动 1，共 44 项。对象表容量调整时加 policy 2 项。

15.5 条件修改用 test-vfs.js concurrency 12（deleted-directory 含移走父目录、发布前写源、条件删除后继）、range 6、prepare 3、cleanup 3、authority 3、path 4、sdk 5、client 3、dirabi 3，另选 policy 2、files 2、persistence 4，共 50 项。

15.5 递归命令选 shell-commands 2（同卷子树、空文件、合并和保护）、files 2、persistence 4、test-pvsh.js 2、test-vfs.js client 3、test-shell-chain.js 5、test-shell-redirect.js 9、普通 test-console.js --persistence 3，共 30 项。

15.5 日用工具和历史同轮选 rtc-driver 1、policy 2、shell-commands 2、files 2、persistence 4、test-pvsh.js 2、test-vfs.js client 3、test-shell-chain.js 5、test-shell-redirect.js 9、普通 test-console.js --pipeline 5、--lists 4、--persistence 3、--chain-exit 1，共 43 项。持久化检查包括默认关闭、原文合并、退出与重启、清空和关闭、损坏文件保护及递归复制删除冷启动。

15.6 终端模型与接口选 infrastructure 8、terminal 1、terminal-waits 11、interactive 1、policy 2、shell-waits 4、test-editor.js 16、test-pvsh.js --colors 4。设备与前台验收用普通 test-console.js --root 4（含矩形拒绝、重绑与恢复）、--sdk 7、--edit 11、--lists 4、--jobs 4、普通 9、--colors 5、--audit 5。各命令先预览。

15.7 像素显示按 infrastructure 8（model.terminal 含栅格、映射与写入量）和 terminal 1 选测。普通 test-boot.js 1 验证标准 VGA 的 VBE 1280×800 与首帧。读取 0xb8000 的专项使用 Cirrus 强制走不支持 32 bpp 时的 VGA 回退，含 test-console.js 默认 9、--sdk 7、--edit 11，test-boot.js --disk 8 与 test-release.js 2。各组先按上文预览。物理屏幕观感及按住 Shift 的救援启动另验，不使用 QMP 读取像素。

15.8 读放大和热点保留用 ShellBridge 构建，先 node "Source Code/tests/host/mm/page-cache/read-patterns.js" --list，再以构建目录替换 --list，3 项。512 字节早退、分散读取和独立热页与 16 MiB 扫描各三轮。先用 test-summary.ps1 -ReportFile 核验精确报告，再用同一 JSON 路径执行 node "Source Code/tests/host/mm/page-cache/read-summary.js" 输出测量摘要。large-read 的三元组顺序为中位数、最小值、最大值。

普通 BuildOnly 经 node "Source Code/tests/host/test-console.js" --list --read-vga 或 --list --read-vbe 预览，分别 7 和 6 项，用普通构建目录替换 --list 执行。私盘 conaudit 记录提交与提示符时刻，outaudit 提供后台负载和仅 VGA 运行的双进程版本验证，真实命令走 pvsh/gcmd。计时两组串行，不与其他 QEMU 并跑。对应夹具变更追加 --audit 5 与 --pipeline 5。用 test-summary.ps1 -ReportFile 检查每份精确报告后可运行 read-summary.js。

15.9 单目标隔离清单变化选 test-xqtb.js 10 项。跨命令持久化用普通 test-console.js --persistence 3 项，含已装卷 hello 的输出与成功状态、通配符、find、管道、短路和重启读回。通配符歧义回滚用 ShellBridge test-shell-chain.js 5 项。按所改夹具选择，先 --list。

16.0 内核编译器切换按[引导指南](../../Documentation/Modules/boot.md#内核编译与栈检查)构建。统一入口 regression.ps1 -Suite 'process,files,persistence,policy,shell-commands' 18 项，先加 -List。复用该轮 ShellBridge 目录运行 test-thread-waits.js 8、test-memory.js images 7、test-floating.js 7、test-kernel-stack.js 1。普通构建运行 test-boot.js 1、test-console.js --pipeline 5。HP 远程构建运行 test-boot.js --remote --case=commands 1。共 48 项。专项先用 --list 替换构建目录，保留对应选项。ShellBridge 启动时核对 memmove 两种重叠方向、零长度、原址与返回指针。

16.0 Phase D 的 Windows 模型通过 tools/host-tools.js 使用 LLVM-MinGW。编译参数变化按模型选测，键盘用 verify-system.js 1 项，终端和时钟用 infrastructure,rtc-driver 9 项，VFS 布局用 test-vfs.js client 3 项。PE 提取与回溯变化选普通 SerialLog + DebugLog 的 test-boot.js --serial 7 项、test-output.js 6 项和 process 8 项。ELF 工具变化选 test-xqtb.js 10 项。反汇编选 test-clang-stack.js 20 项。LLD 布局按上面的 48 项验收，均先预览。

16.1a 应用构建和随附清单变更选 test-xqtb.js 10 项。discovery 包含私有坏源码、系统指纹、清单校验、SDK 快照与 hello 两版。普通构建选 test-boot.js 1 项，ShellBridge 构建选 test-xqtb-system.js 11 项和统一 policy 2 项，均先预览。
