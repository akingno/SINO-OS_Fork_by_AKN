# 14.7 保留工作区的单盘部署演练

本阶段只操作本轮新建的 QEMU 稀疏文件。脚本接收两个构建目录，不提供物理设备入口。真机仍由实验 U 盘启动。参见[实际磁盘布局](HP-Compaq-6730b.md#1455-sata-实测差异)、[串口操作手册](Serial-Remote.md)和[阶段总纲](Stage-14.md#147-保留数据的安装演练)。

## 允许修改的范围

以下为磁盘绝对字节偏移，左闭右开，逻辑扇区 512 字节。P1 位于 [1 MiB, 1 GiB)，P2 位于 [1 GiB, 2 GiB)，设备容量 512,110,190,592 字节。各段都从构建镜像的相同偏移读取。以本次清单中的实际长度为准，不能套用其他构建的终点。

| 顺序 | 内容 | 写入范围 |
| --- | --- | --- |
| 1 | P1 内的 PAVO-SYSTEM | [1048576, 1048576 + 系统卷长度)，终点不得超过 1073741824 |
| 2 | 内核及最后一个扇区的填充 | [4608, 4608 + 内核长度向上对齐到 512 字节)，终点不得超过 1048576 |
| 3 | Loader | [512, 4608) |
| 4 | MBR 引导代码及加载参数 | [0, 440) |

每段单独刷新，引导入口最后更新。**保留 [440, 512)**，包括磁盘签名、分区表和 55 AA。不能把启动 U 盘的短 P1 分区记录覆盖到 SSD。保留内核后的间隙、系统卷到 P1 末尾的余量、P2 和未分配空间。部署前后关闭磁盘句柄再读回，核对四段摘要、受保护字节、两段间隙、P2 全区及未分配区首尾哨兵。引导入口最后更新只能缩短风险窗口，不能保证写入中断时旧系统仍可启动。

## 在 Windows 重现

依赖项目构建环境、QEMU、支持稀疏文件的本地 NTFS、fsutil 和 WSL Debian 的 e2fsprogs。运行期间不要改源码。两次构建使用同一源码，分别记录 Build directory。前一次为救援盘，后一次为部署源。两个 Build ID 必须不同。

~~~powershell
node 'Source Code/tests/host/test-boot.js' --rehearse --list
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote
$rescue = '替换为第一次构建目录'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote
$deploy = '替换为第二次构建目录'
node 'Source Code/tests/host/test-boot.js' --rehearse $deploy $rescue
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\test-summary.ps1 -ReportFile '替换为本轮打印的 boot-rehearsal-report.json 完整路径'
~~~

报告目录中每个 raw 文件逻辑长度约 512 GB，只占用部分物理空间。勿直接复制到不支持稀疏文件的介质。另存的 baseline-p2.ext2 与 rescue-p2.ext2 是完整数据卷副本，相应 .mbr 只保存首扇区。所有文件只属于模拟盘，不能用于恢复 HP 的数据。

## 如何判断演练结果

1. 从虚拟 USB 启动救援构建，使用 14.6 串口 PUT 上传与实机相同内容的 hp146.bin。确认提交状态为 2，GET 逐字节比对，安全停机。离线保存 MBR 与 P2 副本，核对 SHA-256 和只读 e2fsck。
2. 在内存中分别改变目标身份、扇区大小、容量、分区边界、卷状态、UUID、卷标、系统长度、镜像字节和备份条件。检查[规划器](../Source%20Code/tools/hardware/system-plan.js)拒绝这些输入，写入记录为空。
3. 正常副本按表部署，关掉虚拟 USB，只挂载一块 IDE 盘。QMP 核对设备，启动器核对新 Build ID、BIOS 内存根和系统卷内容。串口核对 P2 UUID、可写状态和样本。BIOS 从 IDE 盘读入内存根，内核通过 PIO 访问同盘 P2。
4. 在另一个副本中只写并刷新系统卷的前半段，模拟部署进程停止。先证明 P2 摘要未变，再从救援 USB 引导，重新读回样本。安全停机后重新备份，完整重做四段部署，最后再次验证单盘启动。这只模拟按边界停止写入，不模拟硬盘断电时的扇区撕裂。

**比较时机**：离线部署前后的 P2 摘要必须相同。可写挂载会更新 ext2 元数据，跨启动使用卷身份与文件摘要判断。救援启动后以重新备份的 P2 作为恢复部署的比较基线。

## 本轮证据

基线提交 `5d37277`，包含本轮工作区更改。救援构建为 `hp-20261229-200831-3232ee65`，部署构建为 `hp-20261229-200922-de04eea2`。两个构建的系统卷可以相同，核对实际启动的内核须使用 Build ID。

| 检查 | 结果 | 报告（相对 Build Output/dev/runs） |
| --- | --- | --- |
| 私盘部署、拒绝条件、恢复 | 18/18 | `hp-20261229-200922-de04eea2/disk-boot-PEl1S6/boot-rehearsal-report.json` |
| 选卷 | 4/4 | `vfs-selection-15Z34a/selection-report.json` |
| 持久化 | 4/4 | `regression-20261229-200430-9467c851/regression-report.json` |
| 共用串口命令测试 | 1/1 | `hp-20261229-200650-3c140efb/disk-boot-BV4dK5/boot-remote-report.json` |

本次部署镜像 SHA-256 为 `899573f385f4dbb0e353b1a4d974eccff6d4051d9c591d8bfffd8bf0e3569375`。按顺序写入 [1048576, 1835008)、[4608, 230400)、[512, 4608)、[0, 440)。中断副本仅写入 [1048576, 1441792) 后刷新并停止。救援后重新执行完整四段。

| 本轮私盘数据 | SHA-256 |
| --- | --- |
| 初始 512 字节 MBR 副本 | `123b1c51d8a0b6a607d32f0801efaddd7d89397cc6acbfa445c66e252bcaa158` |
| 基线 P2、正常部署前后、中断后、救援备份、恢复部署前后 | `778bf3905cfc4f7abdf90cbe0bbef465769f37516f65d35ebe239bb2bd5a668e` |
| 四次启动读回的 4097 字节 hp146.bin | `10125aa6efe7654e6480a966a72f016c9bc751f099dd8eb62752f10180c1d7b6` |

两次早期演练在基线阶段停止。第一轮 WSL 未自动挂载工作目录，现按轮次临时挂载并卸载。第二轮检查时将分区长度误作结束位置，已改用结束位置减起点核对。上表部署报告来自修复后重新构建的完整演练。其他三项报告各自对应当时的源码，演练规划器修正未改动这些模块。

## 14.8 接手清单

- 先核对机主本轮任务和实盘写入授权。由机主确认供电、独立 Debian 恢复盘、实验盘和启动选择。两只 Kingston 型号相同，按序列号区分。
- 在独立维护环境确认 P3-512 的总线、型号、序列号、容量、逻辑扇区、分区边界、未挂载且无活动 swap。不要固化 /dev/sda。保留 BIOS IDE 配置。
- 先保存真实磁盘的 MBR、目标系统区原内容及完整 P2 到独立存储，核对可读性和 SHA-256。确认 P2 clean、卷标 PAVO（原 HP 数据卷为 SINO）、UUID 和 hp146.bin 摘要。缺少副本或任何身份不匹配时停止。
- 核对部署源 Build ID、镜像与各段长度。逐段写入、刷新、离线读回，保护区或 P2 有差异时不要启动内置盘。中断后从独立维护介质重新核对数据，按完整范围恢复，不猜测断点。
- 核验通过后再请机主移除外部介质，冷启动并按 [14.8 验收要求](Stage-14.md#148-安装到-ssd-并验证持久化)检查。以上清单不代表已在真机执行。
