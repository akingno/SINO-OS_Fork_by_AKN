# 14.9 · HP 6730b 验收记录

现场为 [HP 6730b](HP-Compaq-6730b.md)，F.13，Legacy BIOS，SATA IDE，单核，COM1 直连 COM3，115200 8N1。沿用 [14.8 的 SSD 安装](HP-SSD-Install.md)。[接手机器与串口操作](Serial-Remote.md)。

**交接状态**　按机主选择保留 SSD 上的远程开发版。HP 已安全关机，串口线接回，Windows 采集停止。日常使用无需连接 Windows。实验 Kingston 已恢复为正常 RamOnly 救援盘。普通版 SSD 项未测，按 14.9.1 约定仅在明确安排发行验收时考虑换装。远程只读拒绝仅在 QEMU 验证。

## 2026-12-29 候选版本

构建目录相对 `Build Output/dev/runs/`。本轮起点 `07e269d`，无已跟踪差异，另有本地未跟踪的 `.claude/`。SSD 运行的是 `32c6804` 的构建，未以新编译结果替代。四份 build.json 记录的构建输入摘要均为 `c9fb42ad3dff887ee0aa53e7f4606dada26251d8c67377ee8542cc935131f53e`。

| 用途 | Build ID 和构建开关（均含 -BuildOnly） | 镜像 SHA-256 |
| --- | --- | --- |
| 普通 Auto | `dev-20261229-223421-2fa02965`，无额外开关 | `46e736809f776a622885fd4a566365cb1ac588f4443d643cf78bf74739ee8269` |
| SSD 开发版 | `hp-20261229-214256-896f3126`，-HpWorkspace -SerialLog -DebugLog -Remote | `f1cffd9939dbc96b1f96c9386a768cd17d5dbf02255bd64f821676e46c5e9674` |
| USB 只读救援 | `ram-20261229-223329-3ec81691`，-RamOnly -SerialLog -DebugLog | `11dfc251f2a50cf3baadd6e72a2433dab002a898465ccf1f6b4194b814bb3ddd` |
| Auto 串口诊断 | `dev-20261229-223506-4cd7969d`，-SerialLog -DebugLog | `888a890fe7f1917e376237df03ccf87eaa15fab91807c657de1a58c55b4a544b` |

本地证据根为 `Build Output/hardware/149-07e269d/`。其中 candidates.json 保存镜像、内核、内核符号和用户符号的摘要及工具版本。各构建目录保留 kernel-normal.exe、user-symbols、build.json 和 boot-manifest.json。普通镜像标志 serialLog、debugLog、remote 均为 false，检查未见串口日志、ShellBridge、remote-once、Loader 串口标记或目标盘序列号明文。故障只改动独立测试副本。

## QEMU 与宿主检查

每项报告相对上表对应构建目录。均通过 test-summary.ps1 -ReportFile 查验。

| 入口 | 结果 | 报告 |
| --- | --- | --- |
| 普通 test-boot.js | 1/1 | boot-dBGv9r/boot-report.json |
| SSD 开发版 --remote | 6/6 | disk-boot-pMLyXI/boot-remote-report.json |
| 只读救援 --ram | 8/8 | disk-boot-WvK4EL/boot-ram-report.json |
| 串口诊断 --serial | 7/7 | serial-boot-2Nto58/serial-report.json |

## 真机证据

下列 SSD 开发版记录来自 2026-12-29。机主观察屏幕并操作键盘、电源、F9 和介质，Windows 负责采集、远程测试与摘要核对。目录名相对上述本地证据根。

| ID | 结论 | 证据 |
| --- | --- | --- |
| HP01 | 开发版独立启动通过，普通版 SSD 未测 | 机主拔下 DB9 和 U 盘从 SSD 冷启动，确认 read-write、pvsh、wc 回读新样本 4097 字节并安全关机。普通 Auto 版只做了无串口 QEMU 启动。按机主选择不换装。 |
| HP02 | 通过 | 空闲超过 30 秒，首键 p、左右移动、退格和 cat 的 Ctrl+C 正常，原提示符可继续使用。 |
| HP03 | 通过 | ssd/requests.jsonl 两次 uptime、date 和 free 见下。 |
| HP04 | 通过 | 串口 ps 取前两行得到表头与 pvsh。Windows 关闭端口时，机主打开 hp14/saved，移动光标、Ctrl+Z、fg、Ctrl+X，确认内容与光标恢复。 |
| HP05 | 复用 14.8 通过 | [同一 SSD 构建两次冷启动](HP-SSD-Install.md)。本次读到 hp14/saved 四行 29 字节。 |
| HP06 | 通过 | ssd/serial.bin，BIOS 内存根、P2 刷新和 data status=0。机主观察到 pvsh，远程握手返回原工作区 UUID。 |
| HP07 | 通过 | 本地草稿 echo local149。远程成功仅 stdout 为 remote149 加 LF，退出 0。缺失文件命令仅 stderr 57 字节，退出 1。机主确认本地提交后仅输出 local149 并回到空提示符。 |
| HP08 | 通过 | 关闭 Windows 采集器，保持线缆连接。重新打开 COM3，reconnected/requests.jsonl 首请求 pwd 返回 /home/user。未见旧命令重放。物理拔线记录另见 14.6。 |
| HP09 | 软件 Panic 定位通过 | 只读实验盘，QEMU 与 HP 的三帧相同，见下文。 |
| HP10 | 通过 | 14.8 安装后已从独立 Debian 12 恢复盘进入 BusyBox 并离线验盘。14.9 重新刷入正常 RamOnly 救援镜像，USB 回读 SHA-256 与上表一致。机主 F9 启动，rescue/ 日志确认 BIOS memory root、data discovery disabled，机主执行 touch hp149-test 返回 read-only session。 |
| HP11 | 真机读写通过，远程只读拒绝仅 QEMU | reconnected/ 中上传、wc、下载 hp14/check149-07e269d.bin，4097 字节，SHA-256 均为 `df68cf711d9c9038d4b56701c7a0fa85d9ce81995791e16cbb5e758de0e2eb38`。--remote read-only 拒绝上传，未破坏实盘以制造失败。 |
| HP12 | 复用 14.6、14.8 通过 | [原上传记录](Serial-Remote.md#两次启动的实机记录)和[迁移前后校验](HP-SSD-Install.md)。不同构建，P2 UUID 及 hp146.bin 摘要一致。 |

机主估计按电源至提示符约 5 秒，含 HP 固件画面，未单独测量固件时长。SSD 首条 LDR ENTER 到 KERNEL ENTER 为 65 ms，到 CONSOLE SHELL ready 为 987 ms，均为 Windows 收到行的时间差。提示符可见时刻以面板为准。串口正常启动记录未出现 dropped-bytes 报告，不能推断线路绝对零丢失。

两次请求完成间隔 63485 ms，耗时 209 和 190 ms。uptime 00:01:40 → 00:02:44，RTC 22:34:23 → 22:35:27，均推进 64 秒，较主机间隔多约 0.52 秒，在整秒显示精度内。PIC 掩码 FFE8，PIT 分频 11931。可管理内存 3033176 KiB（低池 1025472、高池 2007704），两次 used 2300、free 3030876 KiB。

## 故障定位

只用 --ram uuid 在私盘生成的测试副本，改动引导参数 UUID 偏移 408 的最低位，内核、系统卷与匹配符号不变。故障镜像 SHA-256 为 `102ecf8b862d3e8ce5c03b0756ff271ccd128683ab51c3ff08c2618a74e3462b`，实验 USB 回读相同。仅限测试，不能作为恢复盘或安装到 SSD。正常救援镜像为上表对应构建中的 PAVONIS-ram.img。

在 fault/serial.bin 中，最后完整自检为 PAGING protection self-check passed，随后 TIMER IRQ0 行被紧急输出截断，未进入系统卷就绪状态。ext2.mount 阶段报告 System UUID mismatch，面板 Vector 0、Error 4294967295。这里是显式 panic 的参数，非 CPU 异常寄存器快照。面板停机文案仍写着 reset the virtual machine，实机上表示 CPU 已停止。fault/analysis.json 与 qemu-fault/analysis.json 均定位到以下位置。

| 地址 | 位置 |
| --- | --- |
| 0x0001A0B1 | fs::ext2::initialize_startup，src32/fs/ext2/startup.cpp:147 |
| 0x00011D88 | init_thread，src32/kernel.cpp:274 |
| 0x00030567 | kernelEntry，src32/task/scheduler.cpp:104 |

采集器在 Windows 终端 Ctrl+C 时可能以状态 1 退出。保留原始文件，使用 `node "Source Code/tools/hardware/capture.js" analyze "<采集目录>"` 复核。中途重连不会重新发送引导行，reconnected 的离线分析提示 No matching Build ID，身份依据为重新握手的请求记录。只读串口采集会把 HP 固件 ANSI 前缀记为无 Build ID 的片段，按 LDR ENTER 与实际构建编号计次。禁止跨构建套用符号。

本轮未添加常驻测试程序或临时回归入口。故障副本仅存放于本地证据目录，未打包进普通镜像。当前没有 GDB 单步、硬件复位控制、SMP 或运行时 USB 存储支持；只实测了 IDE 路径下的 SSD 工作区，不能据此认定 AHCI 可写。
