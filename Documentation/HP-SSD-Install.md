# 14.8 · HP 6730b 内置盘安装记录

硬件与分区见 [HP 基线](HP-Compaq-6730b.md#1455-sata-实测差异)，安装边界见 [14.7 演练](Install-Rehearsal.md)，日常操作见 [串口手册](Serial-Remote.md)。保持 Legacy BIOS、SATA IDE 和外接电源。

## 部署来源

以下目录均相对 `Build Output/dev/runs/`，源码提交为 `32c6804`。两份镜像均使用 `-BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote`，只在可信的直连串口上使用。

| 用途 | 构建或报告 |
| --- | --- |
| 安装 | `hp-20261229-214256-896f3126/PAVONIS-hp.img` |
| 镜像 SHA-256 | `f1cffd9939dbc96b1f96c9386a768cd17d5dbf02255bd64f821676e46c5e9674` |
| 独立救援构建 | `hp-20261229-214200-c4ce5087` |
| QEMU 私盘 18/18 | `hp-20261229-214256-896f3126/disk-boot-pApnDV/boot-rehearsal-report.json` |

## 写入边界

新卷标为 `PAVO`，原卷标为 `SINO`。先离线备份，再独立改名并验证文件、UUID 和文件系统状态。以改名后完整 P2 的 SHA-256 作为安装前基线。只按当次构建计算的范围更新 P1 系统内容、内核、Loader 和 MBR 前 440 字节，保留字节 440–511。不可将整个镜像写入 SSD。

## 实机状态

2026-12-29 从 Debian 12 安装盘进入 BusyBox。机主确认外接电源与写入目标。内置 ATA P3-512 序列号 `9P50…`，容量 512110190592 字节，逻辑扇区 512 字节。无挂载、无活动 swap。P1 和 P2 的 LBA 范围分别为 [2048, 2097152) 和 [2097152, 4194304)。

独立备份位于 Windows 的 `Build Output/hardware/148-2142/`，不随仓库分发。`prefix.gz` 包含写入前的前 1835008 字节，覆盖所有写入范围，并非整盘副本。`mbr.bin` 为原首扇区，`p2.gz` 在 Windows 上完整解压校验到 1073741824 字节。校验值均为解压后 SHA-256。

| 实盘核验对象 | SHA-256 |
| --- | --- |
| 原 MBR | `a64860eccdf6cce0b114fb956b59aa28f9f4e1419434b908cad0cc6e0d1b1ee8` |
| 原前 1835008 字节 | `3f89ca6798e7d05a0185c5b11ec5a8579ed379ef5d00597e5147f7e3f161c2b0` |
| 原 P2 | `c1d522fdc35f094c9d67f846bf98cf72b02e0da72cf594b78b126b87b699de29` |
| 改名后、部署前后 P2 | `8bc8b7e3931c235cc27050db4b0189161690f008ccc5acb97a90669c2b6a556c` |
| 部署后 MBR | `890020027569d710b030a336ab5404f39bdb898e1c211ca27feb94dafbcdfffe` |
| 保留的 MBR [440,512) | `94c4ca11615bd1c6dec59f7d02f35bfeb415832e2d54a9265137ddbd9409e7de` |
| 部署后前 1835008 字节 | `3a9d28a829aa997c8c88b73de692afdf25be9693a89a52fda93bad765ca5334a` |

用安装介质的 e2label 离线改名。P2 UUID 仍为 `36801d74-b845-4b93-a92f-39c96308216a`。核对安装镜像后依次写入字节 [1048576,1835008)、[4608,230400)、[512,4608)、[0,440)。各段刷新读回通过，分段摘要见 `ranges.json`。引导标识 `PAVOHD01`，两个卷分别为 `PAVO-SYSTEM` 和 `PAVO`，e2fsck -fn 均返回 0。首次进入工作区后写入会改变 P2 摘要，后续须改用文件校验。

## SSD 启动与文件回读

启动日志及远程请求位于 `Build Output/hardware/148-2142/ssd/`。机主拔掉两只 U 盘从内置 SSD 开机，屏幕出现可写的 pvsh。串口确认 `EXT2 BIOS memory root`，即 BIOS 从 SSD 加载 768 KiB 系统卷到内存，系统 UUID 为 `004db7d3a72a86053aa8dbd6214adbb7`。工作区经 IDE 兼容模式的 ATA PIO 访问 P2，日志显示起始 LBA 0x200000 和刷新成功。不能凭内存根标记推断启动介质是 U 盘。

| 记录 | 字节数 | SHA-256 |
| --- | ---: | --- |
| 安装前后及首次启动下载的 hp146.bin | 4097 | `10125aa6efe7654e6480a966a72f016c9bc751f099dd8eb62752f10180c1d7b6` |
| hp1455/b | 17 | `c04735bae4981b202c6d6a2b7924cbe85d8fcd01845d36b6fe1246af7c6dc21a` |
| hp14/saved 改名后及第一次冷启动 | 19 | `f5c962601b413ccda2fc14d64d98479d9fc74c90c2dde15f25ee9922e57f5074` |
| hp14/saved 追加第四行后及第二次冷启动 | 29 | `bc4d15e54f8fe3ae099aa16d303d8ea362584c8addaa2b426d7f82fa770de5e0` |

在 /home/user 下创建 hp14。机主用 edit 保存 log 的首行 first，串口追加 second、third 并改名为 saved。第一次冷启动后目录仅有 saved，下载比对三行一致，随后追加 fourth148。每行均以 LF 结尾。第二次冷启动读回四行，文件逐字节一致，两个历史文件摘要未变。

串口共记录 3 次相同 Build ID 的独立启动、3 次数据挂载成功、3 次 HP SAFE TO POWER OFF 和 17 次成功请求。Windows 采集进程收到 Ctrl+C 时以异常状态退出；随后通过 capture.js analyze 离线重建分析，3 代启动完整，issues 与 crashes 均为空。

## 最终离线核验

两次冷启动结束后，机主再次通过 F9 启动独立 Debian 12 安装盘。核对 ATA 序列号、几何、UUID、无挂载和无 swap 后，从 SSD 直接读回前 1835008 字节，摘要仍为上表的部署后值。P1 内 768 KiB 系统卷 SHA-256 为 `78d3b081ccb2998b29ad78f4c394f4cbff9cfae10367bafd764b89aad378ce00`，与安装源完全一致。P1 和 P2 的 e2fsck -fn 均返回 0，三份文件摘要与上表一致。debugfs 目录里 log 的 inode 为 0，表示已释放的目录项，活动文件 saved 为 inode 17，长度 29 字节。原始核验记录见 `Build Output/hardware/148-2142/final-offline.txt`。

维护盘已卸载，临时 root 串口已关闭。保留两只独立 U 盘和 Windows 的备份。此后正常使用无需插盘；在 pvsh 本地输入 exit 并等到 HP SAFE TO POWER OFF 后再关机。

## 16.1 实机更新

2026-12-31 将 HP 6730b 内置 SSD 从 hp-20261231-032150-7cced3a7 更新至 **hp-20261231-204425-e0dfad4f**。同源码的救援构建为 hp-20261231-204326-3bca5c02，两个构建均已按 ID 归档并验证。部署镜像 SHA-256 为 `1852ddc5f3cf2cdda0c3f75da78ee2af5d532397870bfda50e2fbec02d8931c4`。QEMU 私盘演练 18/18，串口专项 9/9。保留实际部署构建及其 SDK，重新构建会改变目录认证密钥。

本次记录位于 `Build Output/hardware/161-e0dfad4f/`。Debian 维护环境下核对 ATA 身份、布局、UUID、未挂载和无交换区。prefix.bin 和 p2.bin 分别为本次更新前 1835008 字节启动区及完整 1 GiB P2 备份。Windows 复核摘要、文件清单与内存试写结果后，经机主确认按 plan/plan.json 写入并逐段同步读回。启动区更新后 SHA-256 为 `8748219d5d1dfdafad621388f192f182f80117a3f70d1ef8ff8eca592bad68c4`。MBR 字节 440–511 和 P2 摘要未变，P1/P2 写前、写后 e2fsck -fn 均通过。该备份早于应用安装，下次更新须重新备份。

两次无 USB 启动均为 1024×768，系统 UUID 为 6058d9f9feb224bdad77ec859b71bec2，P2 可写。串口记录见 ssd/，应用及符号见 v1/、v2/。同一次开机通过协议 2 安装 hello-dev 两版，各 16280 字节，传输分别耗时 1950、1981 ms，均无重传。每次由机主在 HP 确认。依次运行 /installed/hello-dev.xqtb 得到 v1、v2，手动选回第 1 版得到 v1。冷启动仍为代次 3、选中 1、保留 2，输出 v1，四次退出码均为 0。原四份文件和新增的 /home/user/hp14/check161-e0dfad4f.txt 冷启动读回一致。

## 下次更新前的离线准备

在 Windows 仓库根目录运行[离线分段工具](../Source%20Code/tools/hardware/prepare-update.js)。它读取已有备份和构建文件，先按构建 ID [归档并校验](Development.md#preserve-a-hardware-build)，再生成本地分段和计划，不连接 HP，也不写 SSD。归档失败时保留原构建，不能继续部署。工具能检查备份内部是否一致，无法证明备份来自此刻的目标盘。

1. 用独立恢复介质启动，在未挂载、未启用交换区的情况下，重新确认磁盘身份和分区。先做只读文件系统检查。不要把 14.8 原始备份当作当前状态。
2. 在独立介质保存本次快照。`prefix.bin` 从 LBA 0 开始，至少覆盖整个新镜像长度，最多到 P2 起点。`p2.bin` 是完整的 1 GiB P2。两者均为未压缩文件。另在恢复环境直接从源盘计算对应范围的 SHA-256，并单独计算 MBR 首扇区的摘要。
3. 同目录的 `disk.json` 保存本次读取的 `model`、`serial`、`bytes`、`logical`、`prefixSha256`、`mbrSha256`、`p2Sha256`。容量和扇区大小为字节数，摘要为小写十六进制。完整序列号和备份仅在本地保存。
4. `$build` 指向已验收的远程版构建目录，`$snapshot` 指向快照目录，`$expectedSerial` 从独立设备记录核对，`$out` 指向尚不存在的本地目录。

~~~powershell
node "Source Code/tools/hardware/prepare-update.js" $build $snapshot $expectedSerial $out
~~~

只有成功生成 `plan.json` 后，才可核对四个分段的起止字节（不含终点）和摘要。工具不签发写入授权。恢复环境下的实际写盘仍需单独演练并由机主确认。写前必须复核当前盘身份、备份与清单。按系统卷、内核、Loader、MBR 前 440 字节的顺序逐段刷新和回读，任一不符立即停止。最后检查 MBR 的 [440,512) 及 P2 摘要未变，再离线检查文件系统，保留恢复盘。
