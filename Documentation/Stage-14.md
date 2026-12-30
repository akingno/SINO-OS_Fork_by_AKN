# Stage 14 · HP 6730b 真机启动与双机调试

本地详细计划从 `akn_learning/plan_stage14/scope.md` 进入。每个子阶段单独成文，包含代码入口、分步改动、失败处理、验收和记录表。该目录由 Git 忽略，干净克隆中以本总纲为准。

14.1 已完成三类故障日志与构建开关的首轮验收，14.2 已完成 Windows 回放与 QEMU 串口验证。基线为 Stage 13.9 的 `22baf3f`。14.3 已生成并验证独立 USB 内存根镜像。14.4 已在 HP 上从 USB 冷启动至 gsh（现名 pvsh），14.5 已完成两轮真机交互验收。14.5.5 已通过 IDE 下的 SSD 写入、两轮冷读和离线检查。14.6 已通过 QEMU 和 HP 双向串口、文件传输、断线及冷启动验收。14.7 已完成 QEMU 安装演练。14.8 已通过 [HP 独立启动与两次冷启动验收](HP-SSD-Install.md)。14.7.5 起系统更名为 Pavonis OS，旧实测记录中的 gsh 对应现在的 pvsh。

**第一个里程碑是保持 AHCI，从独立 U 盘进入可操作的 pvsh，Windows 留下从 Loader 到提示符的日志。** 最终目标是从内置 SSD 独立冷启动，保存文件后断电重启能读回，在 Windows 上执行受控的真机命令和故障定位。

先读 [硬件与 BIOS 快照](HP-Compaq-6730b.md)、[镜像布局](../Source%20Code/docs/boot-image.md) 和 [模块选测指南](../Source%20Code/tests/TESTING.md)。下文源码路径相对 `Source Code/`。开发和自动回归继续使用 QEMU，真机记录单独归档。

## 顺序与边界

| 步骤 | 交付物 | 完成证据 |
| --- | --- | --- |
| 14.1 | 构建开关与诊断日志 | 同一源码的开关对照、日志清单和尺寸报告 |
| 14.2 | COM1 输出与 Windows 采集 | QEMU 收到早期日志，串口缺失也能启动 |
| 14.3 | USB 内存根实验镜像 | QEMU 从 USB 启动，全程跳过物理数据盘 |
| 14.4 | HP 首次启动与故障定位 | 真机串口记录与最后成功的初始化点 |
| 14.5 | 真机时钟、键盘、显示和 Shell | 可交互的 pvsh，连续两次冷启动成功 |
| 14.5.5 | SSD 驱动与可写工作区 | 从 U 盘启动，SSD 上的 /home 可写且冷启动后内容一致 |
| 14.6 | 双向开发通道 | Windows 执行命令、传输文件、收取结果和识别重启 |
| 14.7 | 保留数据的安装演练 | QEMU 部署和恢复均保留 P2 |
| 14.7.5 | Pavonis OS 更名 | 普通与 HP 镜像、PavoShell 和宿主工具统一命名 |
| 14.8 | 安装介质与持久化 | SSD 独立启动，文件跨冷启动保存 |
| 14.9 | 真机验收与交接 | 验证开发版独立启动、远程操作与恢复路径 |
| 14.9.1 | 开发文档与模块导航 | [开发总纲](../AGENTS.md)按模块分流，统一 HP 开发机约定 |

14.1–14.3 可以在 Windows 上先完成。14.4 开始由机主选择启动设备并确认实物表现。14.5 后依次完成 14.5.5、14.6、14.7、14.8。若引导卡住，先修复最早失败的步骤，再继续。首轮沿用单核、32 位非 PAE、VGA 文字和内置 PS/2 键盘。SMP、UEFI、原生图形、鼠标、网络、运行时 USB 存储和 GDB 单步均不作为本阶段完成条件。

## Windows 10 启动脚本与现场通知

沿用 PowerShell 脚本，不要求打包 EXE。在仓库根目录打开 Windows PowerShell。仅对已核对的仓库脚本使用以下命令。将示例路径换成本次构建打印的目录，COM3 以设备管理器为准。

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\serial.ps1 -BuildDirectory "Build Output\dev\runs\本次构建编号" -Port COM3 -Reconnect
~~~

执行策略只作用于新进程，退出后失效，无需永久改策略。若仍提示禁止执行，运行 `Get-ExecutionPolicy -List` 并保留原始错误。MachinePolicy 或 UserPolicy 由组策略管理，按该策略处理。提示找不到 node 时检查 Node.js，串口占用时先关闭其他串口终端。看到 Listening 后再开 HP，采集结束按 Ctrl+C。参阅 [Microsoft 的启动参数说明](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_powershell_exe?view=powershell-5.1)和[策略优先级](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_execution_policies?view=powershell-5.1)。

每次需要实物操作时，助手先在当前对话说明设备、动作、预期现象和要反馈的内容，等机主反馈再继续依赖该操作的步骤。14.3 可先在 Windows 和 QEMU 完成。14.4 首次提醒接线、确认端口、准备恢复盘和实验盘、选择启动项。14.5 提醒按键和看屏幕。14.5.5 在切换 BIOS 模式、首次改分区和每次冷启动前分别提醒。14.6 在拔插线测试前说明拔哪一端、何时接回，正常文件提交期间保持连接。14.7–14.9 在部署、拔盘和断电前逐次提醒。不得把无回复当成操作完成。

## 14.1　故障日志

只定义 WARNING（降级后仍能运行）、ERROR（操作或进程失败）和 PANIC（内核停止）。不提供 MESSAGE。默认保留故障，开发构建的 -DebugLog 通过 PAVONIS_DEBUG_LOG 增加故障发生时的启动阶段。正常推进阶段本身不产生消息。原始自检、测试标记、SYS_LOG 和回溯格式保留。详见 [日志契约](<../Source Code/docs/runtime-infrastructure.md>)。

14.2 增加串口采集和离线解析。早期启动标记是独立的启动证据，不应将正常进度冒充故障。完全卡死可能没有最后一条故障记录。分析时保留原文、版本、已确认的影响及待验证原因。

## 14.2　让 Windows 在启动前就能监听

1. 从 `src32/shell_bridge.cpp` 提取可共享的 UART 初始化与收发原语。目标端 COM1 0x3F8，115200、8N1、无流控。Loader 自行初始化，内核接手时明确重设。MBR 空间有限，优先保留现有 BIOS 屏幕报错，第一条串口标记放在 Loader 入口。
2. 早期及 Panic 用有界轮询，限制单字节和整次输出预算。串口缺失、状态恒为 0xFF 或永不就绪时停用输出。不得依赖堆、时钟中断或可能已持有的锁。运行期采用有界队列、分批排空和丢弃计数，禁止关中断等待串口。Panic 允许放弃未发队列。
3. 新增 Windows 采集工具，端口可指定，初始使用 COM3。先开监听再开机。保存原始字节、带主机时间的文本、镜像身份和匹配的符号文件到 `Build Output/hardware/<run-id>/`。串口忙时提示占用，退出释放端口。将启动、断线和再次启动分段。
4. QEMU 比对 0xE9 与串口里的关键标记，检查无 UART、慢接收、连续输出、环形覆盖和可控 Panic。普通测试协议与裸串口日志在 14.6 前互斥，非法组合构建时报错。

**验收**　宿主能从 Loader 一直记录到 Shell，拔掉数据线不阻塞正常启动。可控异常能用本次符号反查到预期函数，缺少符号或版本不符时明确报错。

**实现与验证**　串口默认关闭。用 `.\dev.ps1 -BuildOnly -SerialLog -DebugLog` 构建，Windows 上运行 `.\serial.ps1 -BuildDirectory '<本轮构建目录>' -Port COM3 -Reconnect`，等到 Listening 再启动目标机。[采集与故障解析说明](../Source%20Code/docs/runtime-infrastructure.md#serial-capture)列出了回放命令和文件格式。14.2 仅接收日志。

串口专项 7 项通过，包括模拟 UART 持续忙、无串口启动、Loader 错误和私有盘触发的 Panic。反查到 `initialize_startup` 和 `startup.cpp` 行号。真机冷启动、拔线与重新打开物理端口留待 14.4。

## 14.3　单独构建 USB 内存根镜像

在仓库根目录运行 `powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -RamOnly -SerialLog -DebugLog`，输出 `ram-*\SINO-ram.img`。普通构建默认 Auto，保留 IDE 按需读取。Loader 跳过 `match_ata`，强制以 BIOS EDD 读取启动介质，将只读 ext2 系统卷放入 E820 可用区，沿用 slot 0xffffffff、大小和 UUID 校验。记录 handoff 和实际加载范围。

内核同步跳过 `disk_init()`、ATA inventory 和数据卷自动挂载，保留只读工作区及明确原因。验证没有数据卷时仍能启动 conhost/pvsh。不要仅将数据卷标成只读后继续探盘。运行时无 USB 驱动，首次启动不承诺 U 盘写入。

**验收**　QEMU 的 --ram 专项 8/8。仅接 USB 和另附完全相同的 IDE 克隆盘及有效数据盘时均从 BIOS 加载。RamOnly 不链接 ATA 读写、刷新或 IRQ 入口。真机记录见 14.4。见[镜像契约与写盘核对](../Source%20Code/docs/boot-image.md#hp-experimental-usb-image)。

本轮构建目录为 Build Output/dev/runs/ram-20261229-163041-226971d6/。保留 build.json、boot-manifest.json、kernel-normal.exe 和 user-symbols/。SINO-ram.img 长 1,835,008 字节，SHA-256 为 23fc989c97568b4bd27bfde8dc2a92274efa9c2eb769041a0841b5ca7e482ddb。重建后按新目录重新核对，不复用本轮摘要。

## 14.4　第一次在 HP 上开机

保持 F.13、UEFI Disabled、USB legacy Enabled、AHCI、双核和串口开启。先确认 Linux 恢复 U 盘能够进入安装菜单，退出并拔下。另用实验 U 盘，核对设备后整盘写入镜像并回读校验。Windows 开启采集，机主通过一次性启动菜单选择 USB Hard Drive。

| 最后观察到的现象 | 优先检查 |
| --- | --- |
| 既无串口也无画面 | 主机端口占用、启动项、MBR 签名、EDD、Loader 是否获得控制 |
| Loader 读盘或搬移停止 | BIOS 返回码、分块大小、边界、E820 条目和内存目标 |
| 跳转后无内核入口 | A20、GDT、入口地址、临时栈与串口接管 |
| 开分页后停住 | 页表映射、保留区、根卷是否被分配器覆盖 |
| 中断开启后停住 | IDT、PIC 掩码、首个 PIT 中断、异常现场 |
| 根卷就绪但无提示符 | 可信启动文件、Ring 3 故障、conhost、pvsh、显示帧 |

**验收**　保存至少一次可复现的真机记录。若故障，记录最后成功点、第一处缺失标记与屏幕现象，回到对应模块处理。仅取得故障日志不算首次启动成功。

**14.4 首次冷启动通过。** HP 6730b 从 Kingston DataTraveler 3.0 启动，内核报告 `ram-20261229-163041-226971d6`，与 14.3 已通过 QEMU 的镜像一致。机主用 balenaEtcher 写入，重插后核对前 1,835,008 字节的 SHA-256 与镜像相符。独立 Debian 安装盘由机主确认曾多次成功使用且此后未改动，本轮未重新启动恢复盘。未要求调整 BIOS。

Windows COM3 以 115200 8N1 采集。相对 LDR ENTER 的主机批次到达时间依次为 LOAD +126 ms、KERNEL ENTER +201 ms、IRQ0 +498 ms、BIOS 内存根 +576 ms、CLI ready +721 ms、CONSOLE SHELL ready +897 ms。未记录按下 Enter 的精确时间。开头 72 字节含终端控制序列，解析器单列为未知段。仅一次 LDR ENTER 和匹配 Build ID，没有第二次 PAVONIS 启动的证据。

内存根 slot 0xFFFFFFFF，基址 0x3F340000，长度 0xC0000，UUID 与构建相符。工作区只读符合 RamOnly 预期。实拍可见 PavoShell、80 × 25、彩色提示符和光标，字形偏宽，未见截断。尚未测量显示缩放、持续计时、键盘唤醒或第二次冷启动。

本地记录在 `Build Output/hardware/20261229-164621-a6308cea/`，包含 serial.bin、serial.txt、first-boot.json、first-screen.jpg、manifest.json 和符号。首启快照为前 2432 字节，时间线与摘要见 first-boot.json。验盘证据见同级 stage14.4-20261229-163833-preflight/。本轮无代码改动，未重跑 QEMU。

## 14.5　打通本地交互

沿用 PIC/PIT 100 Hz，核对 IRQ0、调度、阻塞空闲与 IRQ1 唤醒。若失败，先定位兼容路由，再决定是否补最小 ACPI/APIC 支持。检查 i8042 ACK 和扫描码转换，保持 AUX 禁用。对照 E820 可用页统计，4 GiB 以上的 1 GiB 不计入当前非 PAE 管理量。

机主确认 LCD 上 80×25 文字、颜色、光标、滚屏、方向键、退格及 Ctrl+C。运行 `uptime`、`date`、`free`、`ps`、`dmesg` 和 `ps | head -n 2`。检查只读提示及编辑器打开已有文本、退出后恢复提示符。用主机计时比对一分钟内的 uptime 增量并记录偏差。

**验收**　连续两次冷启动到 pvsh，串口与屏幕结果一致，空闲后键盘可唤醒，时钟持续推进，无异常重启。至此达成第一个里程碑。

### 14.5 真机记录（2026-12-29）

第一轮沿用 14.4 的 `ram-20261229-163041-226971d6`，开启 SerialLog 和 DebugLog。采集在 `Build Output/hardware/20261229-164621-a6308cea/`，含原始串口、事件时间、`console-observations.txt` 和 `console-screen.jpg`。命令内容与屏幕结果来自机主，串口只提供启动、进程与诊断记录。

| 场景 | 机主读数 | Windows 对应进程创建记录 |
| --- | --- | --- |
| 空闲后用历史重跑 uptime | 04:38 → 05:45 | 67.046 秒，屏幕增加 67 秒 |
| 含 12 轮 `ps \| head -n 2` 和等待 | 06:22 → 09:11，RTC 16:53:58 → 16:56:47 | 169.267 秒，两种读数均增加 169 秒 |

两次 `free` 的总量均为 3,033,176 KiB，已用从 1,796 变为 1,804 KiB。这两个采样点不能区分缓存和长期增长。按 HP 的 E820 基线对齐后，[4 MiB, 4 GiB) 内可用 759,974 页。扣除页元数据 1,488 页和内存根 192 页，余 758,294 页，正好等于低池 `0x3E970` 加高池 `0x7A8A6`。4 MiB 以下的固定区已排除。

机主验证了 Shift 松开、退格、方向键、历史草稿、Tab 补全和阻塞 `cat` 被 Ctrl+C 中断后执行 `pwd`。在 `edit /boot/about.txt` 中连续输入超过 80 列和 25 行，翻页、Home/End、Ctrl+L、Ctrl+Z → jobs → fg 恢复内容与光标，退出后能列目录、查看进程和日志。首轮发现 Ctrl+C 后下划线暂时变红，已调整行编辑尾部空格的前景色。只读工作区不测保存。

第二轮冷启动使用 `ram-20261229-170054-1761dc78`（基于 `d58ec6c` 的工作树，SerialLog 开，DebugLog 关）。Kingston 回读与镜像 SHA-256 一致。采集在 `Build Output/hardware/20261229-170639-1efb7afb/`。PIC 掩码 `0xFFF8`，PIT 除数 `0x2E9B`，IF=1。E820 收到 28 条，低池、高池和内存根位置与首轮一致。长时间停留后首键 p 只出现一次。

| 第二轮采样窗口 | 起止 tick（100 Hz） | Windows 单调时间差 | 相对偏差 |
| --- | --- | --- | --- |
| pvsh 到第一条外部命令 | 9 → 50,685 | 506.319 秒 | +0.087% |
| 长时间等待至第一轮管道 | 50,685 → 319,522 | 2,688.173 秒 | +0.007% |
| 连续 26 轮管道，首尾均取组长 | 319,522 → 325,601 | 60.781 秒 | +0.015% |

`timing.json` 保存采样点。用 `serial.bin` 中 PROCESS group 的行首偏移匹配 `events.jsonl` 接收批次。接收时间包含串口和主机调度延迟，适合检查时钟停顿，不能用作单条命令耗时。irq1 统计非 AUX 键盘数据，管道区间从 89 增至 239，不记录按键文本。

第二轮机主确认 Ctrl+C 中断 cat 后，未输入下一个字符时下划线已为白色。`pwd` 返回 `/home/user`，`free` 总量、已用、空闲分别为 3,033,176、1,804、3,031,372 KiB，uptime 为 00:54:49，RTC 为 2026-12-29 18:03:50。两轮均只见一次 Loader 入口和一次 Shell ready，无 WARNING、ERROR、PANIC 或异常重启。分析器将 Loader 前的固件控制序列单列为无构建编号的片段，不能按片段数统计启动次数。

自动选测分两批。键盘逻辑 1、RamOnly 8（`ram-20261229-165437-925a81a7`）、普通启动 1 和控制台 9（`dev-20261229-165600-819b15e6`）通过。修复光标后，两项终端模型、第二轮真机镜像的 RamOnly 8 和控制台配色 5（`dev-20261229-170204-1e559cb2`）通过。构建路径均相对 `Build Output/dev/runs/`。未改 RTC 驱动、编辑器或前台 SDK，未追加对应专项。

## 14.5.5　SSD 驱动与可写工作区

以只读模式比对 AHCI 与 IDE，保存原设置和 PCI 资源。优先试 BIOS IDE，检查兼容端口、控制端口、IRQ14/15、IDENTIFY、LBA48 和 512 字节逻辑扇区。光驱与 SSD 分开识别。对照采集容量 512,110,190,592 字节，按扇区读取开头、LBA28 边界两侧和末尾，并验证越界拒绝及超时返回。

若 IDE 兼容路径可靠，允许以 IDE 完成本阶段并记录 BIOS 差异。若仅存在原生 IDE 端口，先按 PCI 资源评估适配。若不可用，单列 14.5.5A 实现 ICH9M AHCI 的 PCI/BAR、MMIO、DMA 缓冲、命令完成、超时复位及 flush，沿用现有块设备接口。先读后写，不在 AHCI 下盲用固定 PIO 端口。

保留 14.3 不探盘的救援镜像。另建 U 盘开发镜像，系统根继续从 BIOS 装入内存。先在私盘验证写入、超时、刷新、错误隔离和安全停机。仅匹配目标设备、分区范围和 UUID 的 ext2 数据分区 P2 可挂到 /home 写入。异常时退回只读并说明原因。

**首次分区可能覆盖 Debian，提前至本阶段。** 先确认恢复盘可启动，向机主核对 SSD 型号、序列号、容量、目标范围与现有分区，确认后才从维护环境操作。保留引导区和从 1 MiB 到 1 GiB 的活动 P1，P2 从 1 GiB 起，建议先分配 1 GiB。在空白 P2 验证有界写、刷新、冷读后再创建数据卷。原有分区和已挂载文件系统禁止裸写试验。

**验收**　在 /home/user 保存、追加、改名并提交，等回收和最终刷新成功后再通知机主断电。两轮 U 盘冷启动读回一致，P1 未变，才进入 14.6。

### 14.5.5 实施与交接

基于 `7978ca4`。HP 选择 BIOS IDE 兼容模式，未启用 14.5.5A。实测资源、扇区摘要和首次改盘记录见 [硬件基线](HP-Compaq-6730b.md#1455-sata-实测差异)。所有专用镜像都必须显式使用 `dev.ps1 -BuildOnly -SerialLog` 加下表的一种开关，构建在 `Build Output/dev/runs/`。根卷从 BIOS 复制进内存，内核拒绝来自 ATA 的根卷交接。

| 选项 | 镜像 | 设备访问 |
| --- | --- | --- |
| `-RamOnly` | SINO-ram.img | 救援用，完全禁用 ATA 探测 |
| `-ProbeReadOnly` | SINO-probe.img | 读取 PCI 配置，兼容模式下 IDENTIFY 和读取；卷与驱动均拒绝写入和刷新 |
| `-HpWorkspace` | SINO-hp.img | 专用写盘构建，退出根 Shell 触发停机；不得当作通用只读盘 |

工作区镜像核对控制器、主通道主设备、型号、序列号字段指纹、容量、LBA48 和刷新能力。指纹只用来防误选，不能抵御伪造。私盘另限定 PIIX3 和测试序列号。严格检查两项 MBR 布局，ATA 写请求在发第一条命令前核对完整区间，并逐扇区限制在 P2。文件系统路径要求 SINO 卷标、指定 UUID、clean 状态及 ext2 挂载检查。身份、布局、格式或刷新异常时不开放可写工作区，不自动格式化。

首次准备由机主授权，在独立 Debian 安装盘的 BusyBox 中完成。Windows 通过直连串口临时使用安装环境的 Shell，临时脚本先校验 SHA-256，再复核 by-id、控制器、容量、分区、未挂载和无 swap。此通道只在安装环境临时启用，与 14.6 无关。P1 保留，P2 清空后放置一次性测试标记。**已准备过的 SSD 不得重复清空或放标记。**

裸写构建 `hp-20261229-182732-087f1a8d`，采集在 `Build Output/hardware/20261229-183530-659127ec/`。P2 内相对 LBA 17、23、40 分别写 1、10、128 扇区。完整样本与空白哨兵已通过关机冷读，遇到部分样本拒绝续写。两次只读工作区警告符合未格式化状态。首版停机文字能在 LCD 看到，COM1 队列尚未排空；后续版本停机时先有界发送队列再停 CPU。

Linux 冷读 P2 前 169 个扇区，SHA-256 为 `586bdab0e339e7f1d985e7afc79e2703eba3507c374c689e0164420430ecf9eb`，与 Windows 根据写入模式独立生成的期望一致。P1 全区未变。随后清除 P2 测试标记，使用安装盘内 e2fsprogs 1.47.0 创建 262144 个 4096 字节块、65536 个 inode 的 ext2，特性 filetype、sparse_super、large_file。卷标 `SINO`，UUID `36801d74-b845-4b93-a92f-39c96308216a`。首次 e2fsck -fn 通过，状态 clean。此后禁止重新执行裸写准备和格式化。

可写镜像 `hp-20261229-184026-e4d55b40/SINO-hp.img`，SHA-256 `a751059bd3957bdb163b3143b50b8eda7eb43849fb38079765403afd44bee130`。采集在 `Build Output/hardware/20261229-184546-743aad9f/`。只用 F9 选实验 U 盘，独立 Debian 安装盘收好。日志应同时出现 `HP P3-512 P2 [2097152,4194304) flush confirmed`、`EXT2 BIOS memory root`、`data status=0x00000000` 和 `CONSOLE SHELL ready`。物理屏幕显示 read-write。

**停机**　保存文件、结束作业、在根 pvsh 输入 `exit`。本构建让 conhost 关闭会话后退出，内核等待进程清理和回收，按卷锁提交 /home，检查未发布 inode、未链接引用、回收、修复记录、设备故障和 clean 状态。仅在看到 `HP SAFE TO POWER OFF` 后按电源键。出现 `HP STOP FAILED` 或没有提示时保留现场检查。其他构建继续由 conhost 重启 Shell。

| 自动验证 | 本地构建与结果 |
| --- | --- |
| 只读探测和范围 | probe-20261229-181035-afe93747 的 disk-boot-T7o309 3/3，vfs-block-0PFQGx 6/6 |
| 普通启动、ATA 故障与等待 | dev-20261229-181603-32612cbf 1/1，regression-20261229-181659-3e53574d 的 ata-read 6/6 和 disk-waits 4/4 |
| 卷选择、私盘 HP | vfs-selection-3VPSIU 4/4，最终 HP 构建的 disk-boot-5v6sje 11/11，包含停机屏幕和串口双重检查 |
| 通用持久化 | dev-20261229-184201-67878c4d 控制台 3/3，regression-20261229-184332-9632a6ee 4/4 |
| 最终共用构建入口 | probe-20261229-185650-0a6f1b6b 的 disk-boot-RkJiRg 3/3，ram-20261229-185751-aaaa809f 的 disk-boot-52M9I2 8/8 |

**2026-12-29 真机验收通过。** 首次可写启动创建 `/home/user/hp1455`，用 edit 写入 a，追加 one 后改名为 b。断电冷读只有 b，内容为 sino、one 两行，共 9 字节。追加 two1455 后再次断电冷读，三行均以 LF 结束，共 17 字节。三个会话均有挂载成功、Shell ready 和安全停机记录，无故障日志。命令及显示由机主确认，COM3 仅接收内核记录。

独立 Debian 安装盘只读复核见同次采集的 `offline-check.txt`。MBR 与 P1 摘要不变，P2 状态 clean，e2fsck -fn 五阶段通过。debugfs 读取 `/user/hp1455/b`，SHA-256 为 `c04735bae4981b202c6d6a2b7924cbe85d8fcd01845d36b6fe1246af7c6dc21a`。旧名 a 对应的空槽 inode 为 0，按路径查询返回 File not found。保留 b 作后续对照。

## 14.6　双向串口、远程命令与文件传输

[Windows 使用方法、协议、权限及断线处理](Serial-Remote.md)。专用构建在 14.5.5 的 HP 命令上追加 `-Remote`。沿用 `tools/shell-test.js` 的请求和结果语义，分离 QEMU TCP 与 Windows 实体串口传输。保留 QEMU 现有协议。真机开发版显式启用，保留本地 conhost，远程命令使用独立会话。先验证只读查询，再测试管道和失败命令。

COM1 只有一个所有者。Loader 至内核握手前仅发文本，握手成功后由同一发送器按帧传送日志、命令、stdout、stderr、退出结果。定义版本、启动标识、请求号、长度上限、校验、超时和重新同步。日志拥塞不能饿死命令回复。Panic 接管时中止请求并用明确的紧急标记恢复文本采集。断线或重启后将未确认命令标为结果未知，不自动重放。

**Windows 入口**　继续使用 14.2 的 `serial.ps1`，真机开机前启动。每轮按 UTC 日期、时分秒和随机后缀存入 `Build Output/hardware/`，增加本地时间及偏移。新增 [`hardware.ps1`](../hardware.ps1)，从第二个窗口按采集目录连接常驻进程，共用同一个 COM 句柄。QEMU 和 HP 共用串口协议与请求实现，分别记录用例和断言，保存每轮 JSON 报告、原始字节、启动代次及分请求结果。二进制文件载荷与日志分开解析。

**文件传输**　开发版按握手能力支持以下操作。每次一个普通文件，建议上限 1 MiB。目录授权、覆盖策略和执行权限相互独立，上传后不自动执行。

| 能力 | 使用方式 | 验收边界 |
| --- | --- | --- |
| GET | 从授权的 /boot、/home/user 下载到 Windows 指定路径 | 14.6 核对已知文件 |
| PUT | 上传到可写 /home/user，默认仅新建，显式替换才覆盖 | 14.6 QEMU 私盘与 HP 实盘均须提交并冷启动回读 |

OPEN 和 READY 协商方向、路径与长度。DATA 每帧最多 1016 字节数据加 8 字节偏移，逐块 ACK，重复块只确认一次写入。逐帧和整文件校验 CRC32，按无进展时长与总时长分别限制等待。FIN 核对总长与校验后才发布，RESULT 区分发布和持久化。上传用 FileStageV2 和目标变化检测，下载用同目录临时文件。发布前失败丢弃临时内容。最终回复丢失记为未知，重连后先回读核对。只读目标明确拒绝 PUT。

**验收**　Windows 发起 `ps`、`free`、管道和不存在的命令，能区分输出、错误和状态。覆盖二进制往返、空文件、长度边界、日志交织、半帧、丢确认、拔线、再次握手与目标重启。原件与回读副本在 Windows 比较 SHA-256。普通发行版和仅采集版均不接受远程命令或文件请求。Stage 14 不实现崩溃监视器、远程刷盘或硬复位。

### 14.6 实测与交接

基于 `2223547`。实机镜像 `hp-20261229-191346-863f3e8b`，SHA-256 `46603130d64a0058de164715d2ad519ac81b92c1e854d1b5a7daea2e5d90c4d3`，Kingston 回读一致。仅 `-HpWorkspace -SerialLog -Remote` 启用，禁止走裸写准备路径。IRQ4 负责 FIFO 收发，可信 conhost 的工作线程收帧，在独立终端启动短时 pvsh。普通镜像与旧 ShellBridge 保持原有入口。串口采集只记录日志和远程请求结果，不会录制本地输入与屏幕。

| 验证 | 结果及本地证据（相对 Build Output） |
| --- | --- |
| 旧通道、交互、等待、命令 | 13/13，`dev/runs/regression-20261229-191549-7ee3da2c/regression-report.json` |
| QEMU 私盘 | 6/6，`dev/runs/hp-20261229-191346-863f3e8b/disk-boot-dwH6eg/boot-remote-report.json`。含 0、1、1016、1017、4096、1 MiB 往返与超限拒绝 |
| HP / COM3 | 15 次请求，含预期错误和中断。离线复核 4/4，`hardware/20261229-191614-d00e1203/remote-report.json`。两次构建号一致，均收到安全停机提示 |
| 实盘 P2 | `/home/user/hp146.bin` 保留给后续验证，4097 字节。原件、热读、冷读 SHA-256 均为 `10125aa6efe7654e6480a966a72f016c9bc751f099dd8eb62752f10180c1d7b6`。14.5.5 的 b 摘要仍一致 |
| 物理断线 | 512 KiB 新文件上传期间拔 HP 侧 DB9。第 151 块重试三次后超时，未发 FIN。HP 本地 pwd 正常，接回后 Windows 可执行 pwd，中断目标不存在，/boot/about.txt 下载成功 |

实机断线复现与结果复核见 [串口手册](Serial-Remote.md)。采集后修正了 Windows 离线分析器把开机前固件控制码计为启动的问题，并补齐失败请求的元数据。离线报告由本次实机资料生成，新增失败元数据未再上机采集。未在 HP 上故意制造 Panic、写满卷、发布后丢失回复、并发改名或强制提交失败。断线验证针对 DB9，未拔 Windows USB 适配器。14.7 的独立演练记录见下节。

## 14.7　保留数据的安装演练

[安装演练与 14.8 写前清单](Install-Rehearsal.md)列出镜像构建命令、写入边界和判定方法。本阶段只用相同布局的 QEMU 私盘演练部署、写入中断和恢复。保留分区表与 P2，核对部署前后离线 P2 摘要、启动后的 Build ID 和 14.6 文件内容。错误布局必须在写入前拒绝。交付允许写入的区间和恢复步骤。

14.7 已完成。[本轮证据](Install-Rehearsal.md#本轮证据)记录 18 项演练与 9 项相关验证。正常部署和中断恢复后均从独立 IDE 私盘进入 pvsh，离线 P2 全卷摘要与串口回读的样本均一致。HP 实盘仍未部署系统，14.8 尚未开始。

## 14.7.5　Pavonis OS 与 PavoShell

新构建使用 `PAVONIS.img`、`PAVONIS-hp.img` 等文件名，串口日志以 `PAVONIS BUILD ID` 标识构建。PavoShell 的程序名为 `pvsh.xqtb`，默认提示符为 `pvsh:~ $`。上文的旧版镜像名和日志用于追溯实测记录。

> 以下兼容行为仅记录当时版本。14.12 C 起的卷标和构建变量见[当前约定](Stage-14.12-C.md)。

引导参数标识改为 `PAVOHD01`，新系统卷与数据卷分别使用 `PAVO-SYSTEM` 和 `PAVO`。引导程序和系统卷须一起更新。14.5.5 创建的 HP 数据卷仍是 `SINO`，内核与宿主工具兼容此旧卷标，不自动重写。SDK 使用 `pavonis::`，启动入口为 `pavonis_startup` 和 `pavonis_thread_start`，旧源码需同步修改并重新编译。构建变量使用 `PAVONIS_` 前缀。未设置新值时仍读取 `SINO_EXT2_READONLY` 和 `SINO_EXT2_UUID`，保留原工作区限制。旧开发盘连接请参考[串口操作说明](Serial-Remote.md)。

## 14.8　安装到 SSD 并验证持久化

**已完成。** [实机记录与备份位置](HP-SSD-Install.md)列出部署范围、镜像和文件摘要。现用构建为 `hp-20261229-214256-896f3126`，保持 BIOS IDE，直接从内置 SSD 开机。以下为已执行的安装条件，不要在日常启动时重复部署。

1. 核对 14.7 的部署范围、实盘身份、P2 备份、UUID 和样本摘要，确认恢复介质可用。
2. 从独立维护环境部署引导代码、Loader、内核和 P1，保留 MBR 字节 440–511 及整个 P2。禁止整盘覆盖、重分区或重新创建数据卷。
3. 刷新并离线核对分区、引导签名、系统内容及 P2 摘要。确认后请机主移除外部介质。首次进入系统核对数据卷身份与 14.6 上传文件。
4. 拔下启动介质，从 SSD 冷启动。用 `edit` 新建并保存文件，执行追加重定向、目录创建和重命名。确认提交成功，完成关机或安全停机后再断电。重启核对内容和目录，检查系统卷未被修改。

**验收**　无需 U 盘即可进入 Shell，数据跨两次冷启动一致。恢复介质仍能启动。保留最终 BIOS 模式、分区布局和实际驱动路径。

## 14.9　收尾与交接

[14.9 实测矩阵、镜像清单与故障定位](HP-Acceptance.md)记录本轮 22 项宿主与 QEMU 结果及 HP 现场证据。机主选择保留内置 SSD 的远程开发版，普通 Auto 镜像没有安装到 HP。已验证开发版不接串口或 U 盘即可从 SSD 冷启动。HP01 的普通版 SSD 冷启动未测，HP11 远程只读拒绝仅在 QEMU 中验证。

在 QEMU 验证普通版无调试串口依赖，在 HP 验证开发版独立启动、采集与远程命令。用一次受控故障验证主机定位链路，故障注入仅存在于测试构建。记录一次冷启动到提示符耗时、时钟偏差、日志丢弃数、可管理内存和 SSD 读写结果。

每轮保存提交号与工作树差异、构建选项、Build ID、镜像摘要、符号、BIOS 变化、原始串口日志、命令结果、人工观察和未解决问题。变更硬件基线时保留原始快照和实测差异。将稳定测试及工具用法写入正式文档，处理临时测试登记。未实测项明确标注，不能用 QEMU 结果替代。

## 14.9.1 开发机与模块交接

HP 的 SSD 长期保留远程开发版，拔掉串口线仍可独立启动。HP01 中普通版 SSD 的验证留给明确安排的发行验收，不作为日常开发的待办。连接和操作见 [Windows 操作手册](Serial-Remote.md)。

根目录和源码 README 简述实测平台及远程能力。[模块导航](../AGENTS.md#模块导航)按任务链接文档、源码和验证入口。跨模块改动按接口补读，例如文件页缓存涉及物理页归属时再查内存管理。

## 选测和完成记录

实施时按当时的 [TESTING.md](../Source%20Code/tests/TESTING.md) 逐步选择。下表列出当前可复用的入口，具体组合取决于实际改动，不是本次已执行的结果。

| 涉及内容 | 现有验证入口 |
| --- | --- |
| 日志 | `test-dmesg.js` 2 项，指南中日志与诊断组合共 12 项，已含普通启动 |
| 引导 | `test-boot.js` 普通 1 项，`--disk`、`--demand` 各 8 项，按影响选取 |
| 控制台 | `test-console.js` 普通 9 项，`--sdk` 7 项，`--edit` 11 项，分模块选择 |
| 块设备与卷 | `test-vfs.js block` 6 项、`selection` 4 项、`regression.ps1 -Suite persistence` 4 项 |

独立脚本位于 `Source Code/tests/host/`。执行前说明命令、原因和数量，按入口预览。每个开发步骤自动用例合计不超过 50，每专项不超过 20。成功只查本轮摘要。新增临时验证在 `tests/development/INDEX.md` 登记，稳定入口同步更新指南。仅修改本文不运行系统回归。

当前 BIOS 保持 IDE，P1 已安装系统，P2 为 PAVO 工作区。正常启动不插 U 盘。实验 Kingston 已恢复为 RamOnly 只读救援盘，保留独立 Debian 安装盘。Windows 连接步骤见[串口手册](Serial-Remote.md)。
