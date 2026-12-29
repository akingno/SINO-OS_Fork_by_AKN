# SINO 真机参考机 · HP Compaq 6730b

这台笔记本专用于 SINO。内置 SSD 上的 Debian 12 可以被替换。**保留可独立启动的 Linux 安装 U 盘作为恢复介质**，制作 SINO 启动盘时使用另一只 U 盘。写盘前按型号、容量和连接方式重新识别目标，盘符和设备编号可能变化。

资料来自机主提供的 System Information、五张 F.13 设置照片、此前读取的 Debian 12 `sino-hardware.txt` 以及两次串口收发实测。原始报告在外置盘，整理时未重新挂载。下文记录采集时的状态，未记录的选项不推测默认值。代码对照基于 `22baf3f`。[14.4 实测](Stage-14.md) 已确认 SINO 从 USB 冷启动到 gsh。

## 整机配置

| 项目 | 采集值 |
| --- | --- |
| 制造商、型号 | Hewlett-Packard · HP Compaq 6730b |
| SKU、System ID | FN021UT#ABA · 30DD |
| ROM | 68PDD Ver. F.13，日期原文 12/08/2009 |
| Video BIOS、键盘控制器版本 | INTEL 1625 · 96.22 |
| CPU | Intel Core 2 Duo P8600，2.40 GHz，双核 |
| 内存 | 4096 MB DDR2，Samsung 2 GB + Kingston 2 GB（机主提供） |
| 芯片组与显示 | Intel Mobile 4 Series，集显 8086:2A42，Linux 使用 i915drmfb |
| SATA | Intel ICH9M/ICH9M-E 四端口，AHCI 模式 8086:2929，PCI 00:1f.2 |
| SSD | KingSpec P3-512，2.5 英寸 SATA III，512,110,190,592 字节，逻辑和物理扇区均为 512 字节 |
| USB 控制器 | Intel ICH9，6 个 UHCI（8086:2934–2939），2 个 EHCI（8086:293A、293C） |
| 有线网络 | Broadcom NetLink BCM5787M，14E4:1693 |
| 无线网络 | Intel PRO/Wireless 5100 AGN，8086:4237，FCC ID PD9512ANMU |
| 其他无线设备 | 蓝牙 FCC ID QDS-BRCM1018，未安装 WWAN |
| 输入 | i8042，AT Translated Set 2 内置键盘，Synaptics PS/2 触摸板 |
| 串口 | 原生九针 RS-232，16550A，COM1，I/O 0x3F8，IRQ4 |
| 电池 | 主电池存在，未安装第二块电池 |

机身、资产标签和电池序列号不影响驱动识别，未收录。

## BIOS 设置快照

以下各表按照片菜单分组。Enabled 和 Disabled 表示当时选中的值。表内只列照片可见项。

### Built-In Device Options（图 1）

| 设置 | 值 |
| --- | --- |
| Wireless Button State | Enabled |
| Embedded WLAN Device | Enabled |
| Embedded Bluetooth Device | Enabled |
| Network Interface Controller (LAN) | Enabled |
| LAN/WLAN Switching | Enabled |
| Wake on LAN | Boot to Network |
| Optical Disk Drive | Enabled |
| Fingerprint Device | Disabled |
| Audio Device | Enabled |
| Modem Device | Enabled |
| Microphone | Enabled |

### Port Options（图 2）

Serial port、Parallel port、Flash media reader、USB Port、1394 Port、Express Card Slot 均为 Enabled。

### Boot Options（图 3）

| 设置 | 值 |
| --- | --- |
| Startup Menu Delay (Sec) | 0 |
| Custom Logo | Disabled |
| Display Diagnostic URL | Disabled |
| CD-ROM boot | Enabled |
| SD card boot | Disabled |
| Floppy boot | Disabled |
| PXE Internal NIC boot | Disabled |
| MultiBoot / Express Boot Popup Delay (Sec) | 0 |

Boot Order 从高到低排列如下。设备列在顺序中不代表对应启动开关已打开。

1. Notebook Hard Drive
2. Notebook Upgrade Bay
3. USB Floppy
4. USB CD-ROM
5. USB Hard Drive
6. Notebook Ethernet
7. SD Card
8. Dock Upgrade Bay

### Device Configurations（图 4、5）

| 设置 | 值 |
| --- | --- |
| USB legacy support | Enabled |
| Parallel port mode | ECP |
| Fan Always on while on AC Power | Enabled |
| LAN Power Save | Enabled |
| Data Execution Prevention | Enabled |
| SATA Device Mode | **AHCI**，另可选 IDE |
| Secondary Battery Fast Charge | Enabled |
| HP QuickLook 2 | Enabled |
| Virtualization Technology | Disabled |
| Dual Core CPU | Enabled |
| UEFI Boot Mode | **Disabled** |
| Wake on USB | Enabled |
| Numlock state at boot | Off |

## 串口实测

Windows 主机 COM3（当时为 VCP0）经 USB 转 RS-232 DB9 母头线接 HP COM1（Debian 的 `/dev/ttyS0`）。两端使用 **115200、8N1、无流控**。Windows 更换 USB 口后需复核 COM 编号。无需额外购买交叉适配器。

| 方向 | 对端已收到的文本 |
| --- | --- |
| HP → Windows | `Hello from HP 6730b!` |
| Windows → HP | `Hello from SINO Development Host!` |

两次短文本验证了接线与收发方向。持续传输、SINO 自行初始化 UART、IRQ4、崩溃输出和远程命令仍待实测。串口监听程序和测试工具应协调串口占用。

## 磁盘与内存实测

Linux 以传统 BIOS 方式启动。内置盘当时为 `sda`，MBR，含 ext4 主分区、扩展分区及逻辑 swap。另见 `sdb`，DataTraveler 3.0，61,920,509,952 字节，报告列出 ISO9660、VFAT、exFAT。仅凭该记录不能认定哪只 U 盘是恢复盘。

Linux 报告列出 25 条 BIOS E820 记录。下表只摘录 usable 范围，两端均包含。其余区域含固件、ACPI、MMIO 等保留空间。每次启动以当次 E820 为准。

14.5 第二次 USB 冷启动时，SINO Loader 交给内核 28 条记录（上限 32），两轮可管理页数均为 758,294，合 3,033,176 KiB，与下表按页裁剪并扣除固定占用后的结果相符。串口只记录了条目数与页统计，无法据此定位具体差异。不要将 25 或 28 写成启动条件。详见 [14.5 实测](Stage-14.md#145-打通本地交互)。

| 起始物理地址 | 结束物理地址 |
| --- | --- |
| 0x00001000 | 0x0009FBFF |
| 0x00100000 | 0xB60CFFFF |
| 0xB60E0000 | 0xB60EFFFF |
| 0xB60F2000 | 0xB99DCFFF |
| 0xB9BDD000 | 0xB9E92FFF |
| 0xB9E9B000 | 0xB9EBEFFF |
| 0xB9FFF000 | 0xB9FFFFFF |
| 0x100000000 | 0x13FFFFFFF |

4 GiB 以下合计约 2972.27 MiB，另有 1024 MiB 位于 4 GiB 以上。Debian 的 MemTotal 为 3,907,040 kB。SINO 的非 PAE 分页只能使用前一部分，还需扣除启动保留区、内核及管理开销。不要将 4096 MiB 当作 `free` 应显示的容量。

## 对照 SINO 时需要区分的条件

| 领域 | 已知条件和验证边界 |
| --- | --- |
| 引导 | 传统 BIOS、USB legacy 和 USB Hard Drive 选项与 [MBR 镜像](../Source%20Code/docs/boot-image.md) 匹配。14.4 已实测 BIOS 读取、内存搬移及 VGA 文本显示。 |
| 系统卷 | [Loader](../Source%20Code/src32/loader.asm) 在 Auto 下比对传统 ATA 设备的 MBR。无匹配或多重匹配时使用 BIOS 将 ext2 系统卷复制到内存。唯一相同的 IDE 克隆盘可能被选中。可通过 [启动代码](../Source%20Code/src32/fs/ext2/startup.cpp) 的 `EXT2 BIOS memory root` 或 `EXT2 ATA demand root slot=` 区分。 |
| 持久化 | BIOS 从 USB 读入系统卷不代表内核可读写 U 盘。14.4 实机所用 RamOnly 已禁用 ATA 探测和数据卷选择。现有 [ATA 驱动](../Source%20Code/src32/disk.cpp) 使用 0x1F0/0x170。AHCI 下不能据此访问 SSD。切换 IDE 后的端口和 IRQ 尚未测量。 |
| 串口 | [内核日志](../Source%20Code/src32/klog.cpp) 向 0xE9 输出。14.4 已通过 COM1 → COM3 收到 Loader 到 Shell 的启动记录。[ShellBridge](../Source%20Code/src32/shell_bridge.cpp) 在测试构建使用 COM1。若共用 UART，需区分日志和协议数据，避免破坏命令响应。 |
| 中断 | Linux 使用 IO-APIC，定时器映射至输入 2，键盘至输入 1。14.5 已实测 SINO 传统 PIC/PIT 路径，IRQ0 以 100 Hz 推进，长时间空闲后 IRQ1 键盘输入可唤醒 Shell。 |
| 控制台 | i8042 使用 0x60/0x64，键盘 IRQ1，辅助设备 IRQ12。14.5 已验证内置键盘、80×25 文字、颜色、光标、滚屏、编辑器暂停和恢复。LCD 字形偏宽但可读，未测原生图形模式或触摸板。 |
