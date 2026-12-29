# Stage 14 · HP 6730b 真机启动与双机调试

本地详细计划从 `akn_learning/plan_stage14/scope.md` 进入。每个子阶段单独成文，包含代码入口、分步改动、失败处理、验收和记录表。该目录由 Git 忽略，干净克隆中以本总纲为准。

14.1 已完成三类故障日志与构建开关的首轮验收，14.2 已完成 Windows 回放与 QEMU 串口验证。基线为 Stage 13.9 的 `22baf3f`。14.3 已生成并验证独立 USB 内存根镜像。14.4 已在 HP 上从 USB 冷启动至 gsh，14.5 及以后待验。

**第一个里程碑是保持 AHCI，从独立 U 盘进入可操作的 gsh，Windows 留下从 Loader 到提示符的日志。** 最终目标是从内置 SSD 独立冷启动，保存文件后断电重启能读回，在 Windows 上执行受控的真机命令和故障定位。

先读 [硬件与 BIOS 快照](HP-Compaq-6730b.md)、[镜像布局](../Source%20Code/docs/boot-image.md) 和 [模块选测指南](../Source%20Code/tests/TESTING.md)。下文源码路径相对 `Source Code/`。开发和自动回归继续使用 QEMU，真机记录单独归档。

## 顺序与边界

| 步骤 | 交付物 | 完成证据 |
| --- | --- | --- |
| 14.1 | 构建开关与诊断日志 | 同一源码的开关对照、日志清单和尺寸报告 |
| 14.2 | COM1 输出与 Windows 采集 | QEMU 收到早期日志，串口缺失也能启动 |
| 14.3 | USB 内存根实验镜像 | QEMU 从 USB 启动，全程跳过物理数据盘 |
| 14.4 | HP 首次启动与故障定位 | 真机串口记录与最后成功的初始化点 |
| 14.5 | 真机时钟、键盘、显示和 Shell | 可交互的 gsh，连续两次冷启动成功 |
| 14.5.5 | SSD 驱动与可写工作区 | 从 U 盘启动，SSD 上的 /home 可写且冷启动后内容一致 |
| 14.6 | 双向开发通道 | Windows 执行命令、传输文件、收取结果和识别重启 |
| 14.7 | 保留数据的安装演练 | QEMU 部署和恢复均保留 P2 |
| 14.8 | 安装介质与持久化 | SSD 独立启动，文件跨冷启动保存 |
| 14.9 | 真机验收与交接 | 普通版和开发版分别验收，恢复路径可用 |

14.1–14.3 可以在 Windows 上先完成。14.4 开始由机主选择启动设备并确认实物表现。14.5 后依次完成 14.5.5、14.6、14.7、14.8。若引导卡住，先修复最早失败的步骤，再继续。首轮沿用单核、32 位非 PAE、VGA 文字和内置 PS/2 键盘。SMP、UEFI、原生图形、鼠标、网络、运行时 USB 存储和 GDB 单步均不作为本阶段完成条件。

## Windows 10 启动脚本与现场通知

沿用 PowerShell 脚本，不要求打包 EXE。在仓库根目录打开 Windows PowerShell。仅对已核对的仓库脚本使用以下命令。将示例路径换成本次构建打印的目录，COM3 以设备管理器为准。

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\serial.ps1 -BuildDirectory "Build Output\dev\runs\本次构建编号" -Port COM3 -Reconnect
~~~

执行策略只作用于新进程，退出后失效，无需永久改策略。若仍提示禁止执行，运行 `Get-ExecutionPolicy -List` 并保留原始错误。MachinePolicy 或 UserPolicy 由组策略管理，按该策略处理。提示找不到 node 时检查 Node.js，串口占用时先关闭其他串口终端。看到 Listening 后再开 HP，采集结束按 Ctrl+C。参阅 [Microsoft 的启动参数说明](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_powershell_exe?view=powershell-5.1)和[策略优先级](https://learn.microsoft.com/en-us/powershell/module/microsoft.powershell.core/about/about_execution_policies?view=powershell-5.1)。

每次需要实物操作时，助手先在当前对话说明设备、动作、预期现象和要反馈的内容，等机主反馈再继续依赖该操作的步骤。14.3 可先在 Windows 和 QEMU 完成。14.4 首次提醒接线、确认端口、准备恢复盘和实验盘、选择启动项。14.5 提醒按键和看屏幕。14.5.5 在切换 BIOS 模式、首次改分区和每次冷启动前分别提醒。14.6 在拔插线测试前说明拔哪一端、何时接回，正常文件提交期间保持连接。14.7–14.9 在部署、拔盘和断电前逐次提醒。不得把无回复当成操作完成。

## 14.1　故障日志

只定义 WARNING（降级后仍能运行）、ERROR（操作或进程失败）和 PANIC（内核停止）。不提供 MESSAGE。默认保留故障，开发构建的 -DebugLog 通过 SINO_DEBUG_LOG 增加故障发生时的启动阶段。正常推进阶段本身不产生消息。原始自检、测试标记、SYS_LOG 和回溯格式保留。详见 [日志契约](<../Source Code/docs/runtime-infrastructure.md>)。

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

内核同步跳过 `disk_init()`、ATA inventory 和数据卷自动挂载，保留只读工作区及明确原因。验证没有数据卷时仍能启动 conhost/gsh。不要仅将数据卷标成只读后继续探盘。运行时无 USB 驱动，首次启动不承诺 U 盘写入。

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
| 根卷就绪但无提示符 | 可信启动文件、Ring 3 故障、conhost、gsh、显示帧 |

**验收**　保存至少一次可复现的真机记录。若故障，记录最后成功点、第一处缺失标记与屏幕现象，回到对应模块处理。仅取得故障日志不算首次启动成功。

**14.4 首次冷启动通过。** HP 6730b 从 Kingston DataTraveler 3.0 启动，内核报告 `ram-20261229-163041-226971d6`，与 14.3 已通过 QEMU 的镜像一致。机主用 balenaEtcher 写入，重插后核对前 1,835,008 字节的 SHA-256 与镜像相符。独立 Debian 安装盘由机主确认曾多次成功使用且此后未改动，本轮未重新启动恢复盘。未要求调整 BIOS。

Windows COM3 以 115200 8N1 采集。相对 LDR ENTER 的主机批次到达时间依次为 LOAD +126 ms、KERNEL ENTER +201 ms、IRQ0 +498 ms、BIOS 内存根 +576 ms、CLI ready +721 ms、CONSOLE SHELL ready +897 ms。未记录按下 Enter 的精确时间。开头 72 字节含终端控制序列，解析器单列为未知段。仅一次 LDR ENTER 和匹配 Build ID，没有第二次 SINO 启动的证据。

内存根 slot 0xFFFFFFFF，基址 0x3F340000，长度 0xC0000，UUID 与构建相符。工作区只读符合 RamOnly 预期。实拍可见 SI-SHELL、80 × 25、彩色提示符和光标，字形偏宽，未见截断。尚未测量显示缩放、持续计时、键盘唤醒或第二次冷启动。

本地记录在 `Build Output/hardware/20261229-164621-a6308cea/`，包含 serial.bin、serial.txt、first-boot.json、first-screen.jpg、manifest.json 和符号。首启快照为前 2432 字节，时间线与摘要见 first-boot.json。验盘证据见同级 stage14.4-20261229-163833-preflight/。本轮无代码改动，未重跑 QEMU。

## 14.5　打通本地交互

沿用 PIC/PIT 100 Hz，核对 IRQ0、调度、阻塞空闲与 IRQ1 唤醒。若失败，先定位兼容路由，再决定是否补最小 ACPI/APIC 支持。检查 i8042 ACK 和扫描码转换，保持 AUX 禁用。对照 E820 可用页统计，4 GiB 以上的 1 GiB 不计入当前非 PAE 管理量。

机主确认 LCD 上 80×25 文字、颜色、光标、滚屏、方向键、退格及 Ctrl+C。运行 `uptime`、`date`、`free`、`ps`、`dmesg` 和 `ps | head -n 2`。检查只读提示及编辑器打开已有文本、退出后恢复提示符。用主机计时比对一分钟内的 uptime 增量并记录偏差。

**验收**　连续两次冷启动到 gsh，串口与屏幕结果一致，空闲后键盘可唤醒，时钟持续推进，无异常重启。至此达成第一个里程碑。

## 14.5.5　SSD 驱动与可写工作区

以只读模式比对 AHCI 与 IDE，保存原设置和 PCI 资源。优先试 BIOS IDE，检查兼容端口、控制端口、IRQ14/15、IDENTIFY、LBA48 和 512 字节逻辑扇区。光驱与 SSD 分开识别。对照采集容量 512,110,190,592 字节，按扇区读取开头、LBA28 边界两侧和末尾，并验证越界拒绝及超时返回。

若 IDE 兼容路径可靠，允许以 IDE 完成本阶段并记录 BIOS 差异。若仅存在原生 IDE 端口，先按 PCI 资源评估适配。若不可用，单列 14.5.5A 实现 ICH9M AHCI 的 PCI/BAR、MMIO、DMA 缓冲、命令完成、超时复位及 flush，沿用现有块设备接口。先读后写，不在 AHCI 下盲用固定 PIO 端口。

保留 14.3 不探盘的救援镜像。另建 U 盘开发镜像，系统根继续从 BIOS 装入内存。先在私盘验证写入、超时、刷新、错误隔离和安全停机。仅匹配目标设备、分区范围和 UUID 的 ext2 数据分区 P2 可挂到 /home 写入。异常时退回只读并说明原因。

**首次分区可能覆盖 Debian，提前至本阶段。** 先确认恢复盘可启动，向机主核对 SSD 型号、序列号、容量、目标范围与现有分区，确认后才从维护环境操作。保留引导区和从 1 MiB 到 1 GiB 的活动 P1，P2 从 1 GiB 起，建议先分配 1 GiB。在空白 P2 验证有界写、刷新、冷读后再创建数据卷。原有分区和已挂载文件系统禁止裸写试验。

**验收**　在 /home/user 保存、追加、改名并提交，等回收和最终刷新成功后再通知机主断电。两轮 U 盘冷启动读回一致，P1 未变，才进入 14.6。

## 14.6　双向串口、远程命令与文件传输

复用 `tools/shell-test.js` 的请求和结果语义，分离 QEMU TCP 与 Windows 实体串口传输。保留 QEMU 现有协议。真机开发版显式启用，保留本地 conhost，远程命令使用独立会话。先验证只读查询，再测试管道和失败命令。

COM1 只有一个所有者。Loader 至内核握手前仅发文本，握手成功后由同一发送器按帧传送日志、命令、stdout、stderr、退出结果。定义版本、启动标识、请求号、长度上限、校验、超时和重新同步。日志拥塞不能饿死命令回复。Panic 接管时中止请求并用明确的紧急标记恢复文本采集。断线或重启后将未确认命令标为结果未知，不自动重放。

**Windows 入口**　继续使用 14.2 的 `serial.ps1`，真机开机前启动。每轮按 UTC 日期、时分秒和随机后缀存入 `Build Output/hardware/`，增加本地时间及偏移。拟增加 `hardware.ps1`，从第二个窗口按采集目录连接常驻进程，共用同一个 COM 句柄。QEMU 和 HP 共用测试步骤、用例 ID 和断言，保存每轮 JSON 报告、原始字节、启动代次及分请求结果。二进制文件载荷与日志分开解析。

**文件传输提案**　开发版按握手能力支持以下操作。每次一个普通文件，建议上限 1 MiB。目录授权、覆盖策略和执行权限相互独立，上传后不自动执行。

| 能力 | 使用方式 | 验收边界 |
| --- | --- | --- |
| GET | 从授权的 /boot、/home/user 下载到 Windows 指定路径 | 14.6 核对已知文件 |
| PUT | 上传到可写 /home/user，默认仅新建，显式替换才覆盖 | 14.6 QEMU 私盘与 HP 实盘均须提交并冷启动回读 |

OPEN 和 READY 协商方向、路径与长度。DATA 每帧最多 1016 字节数据加 8 字节偏移，逐块 ACK，重复块只确认一次写入。逐帧和整文件校验 CRC32，按无进展时长与总时长分别限制等待。FIN 核对总长与校验后才发布，RESULT 区分发布和持久化。上传用 FileStageV2 和目标变化检测，下载用同目录临时文件。发布前失败丢弃临时内容。最终回复丢失记为未知，重连后先回读核对。只读目标明确拒绝 PUT。

**验收**　Windows 发起 `ps`、`free`、管道和不存在的命令，能区分输出、错误和状态。覆盖二进制往返、空文件、长度边界、日志交织、半帧、丢确认、拔线、再次握手与目标重启。原件与回读副本在 Windows 比较 SHA-256。普通发行版和仅采集版均不接受远程命令或文件请求。Stage 14 不实现崩溃监视器、远程刷盘或硬复位。

## 14.7　保留数据的安装演练

用相同布局的 QEMU 私盘演练部署、写入中断和恢复。保留分区表与 P2，核对部署前后离线 P2 摘要、启动后的 Build ID 和 14.6 文件内容。错误布局必须在写入前拒绝。交付允许写入的区间和恢复步骤。

## 14.8　安装到 SSD 并验证持久化

1. 核对 14.7 的部署范围、实盘身份、P2 备份、UUID 和样本摘要，确认恢复介质可用。
2. 从独立维护环境部署引导代码、Loader、内核和 P1，保留 MBR 字节 440–511 及整个 P2。禁止整盘覆盖、重分区或重新创建数据卷。
3. 刷新并离线核对分区、引导签名、系统内容及 P2 摘要。确认后请机主移除外部介质。首次进入系统核对数据卷身份与 14.6 上传文件。
4. 拔下启动介质，从 SSD 冷启动。用 `edit` 新建并保存文件，执行追加重定向、目录创建和重命名。确认提交成功，完成关机或安全停机后再断电。重启核对内容和目录，检查系统卷未被修改。

**验收**　无需 U 盘即可进入 Shell，数据跨两次冷启动一致。恢复介质仍能启动。保留最终 BIOS 模式、分区布局和实际驱动路径。

## 14.9　收尾与交接

分别验证普通版无调试串口依赖、开发版可采集与执行命令。用一次受控故障验证主机定位链路，故障注入仅存在于测试构建。记录一次冷启动到提示符耗时、时钟偏差、日志丢弃数、可管理内存和 SSD 读写结果。

每轮保存提交号与工作树差异、构建选项、Build ID、镜像摘要、符号、BIOS 变化、原始串口日志、命令结果、人工观察和未解决问题。变更硬件基线时保留原始快照和实测差异。将稳定测试及工具用法写入正式文档，处理临时测试登记。未实测项明确标注，不能用 QEMU 结果替代。

## 选测和完成记录

实施时按当时的 [TESTING.md](../Source%20Code/tests/TESTING.md) 逐步选择。下表列出当前可复用的入口，具体组合取决于实际改动，不是本次已执行的结果。

| 涉及内容 | 现有验证入口 |
| --- | --- |
| 日志 | `test-dmesg.js` 2 项，指南中日志与诊断组合共 12 项，已含普通启动 |
| 引导 | `test-boot.js` 普通 1 项，`--disk`、`--demand` 各 8 项，按影响选取 |
| 控制台 | `test-console.js` 普通 9 项，`--sdk` 7 项，`--edit` 11 项，分模块选择 |
| 块设备与卷 | `test-vfs.js block` 6 项、`selection` 4 项、`regression.ps1 -Suite persistence` 4 项 |

独立脚本位于 `Source Code/tests/host/`。执行前说明命令、原因和数量，按入口预览。每个开发步骤自动用例合计不超过 50，每专项不超过 20。成功只查本轮摘要。新增临时验证在 `tests/development/INDEX.md` 登记，稳定入口同步更新指南。仅修改本文不运行系统回归。

交接记录按步骤追加，格式为「步骤 / 状态 / 提交与构建 / QEMU 摘要 / 真机日志目录 / 人工确认 / 下一处阻塞」。14.1–14.3 已完成宿主或 QEMU 验证，14.4 已完成一次真机冷启动，14.5 尚未开始。
