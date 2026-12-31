# 从 Windows 协助操作真机上的 Pavonis OS

> 给接手的 AI：先读本文和[这台 HP 的整机配置、BIOS 设置与串口实测](HP-Compaq-6730b.md)，按当前任务操作。Windows 上能完成的检查和测试由你执行。需要机主操作时，每次只给一个明确步骤，说明预期画面，等机主反馈再继续。

## 先确认现场

当前基线为 [16.1 SSD 远程开发版](HP-SSD-Install.md#161-实机更新)。[14.9 验收记录](HP-Acceptance.md)确认保留远程开发版。实验 Kingston 现为只读救援盘，不提供远程命令。串口协议见 [14.6 实测与交接](Stage-14.md#146-实测与交接)。换会话后先核对现场，不能把历史记录当成当前连接。

| 需要确认 | 已验证的配置 |
| --- | --- |
| 目标机 | [HP Compaq 6730b 整机配置](HP-Compaq-6730b.md#整机配置)，Core 2 Duo P8600、4 GB RAM、KingSpec P3-512 SSD |
| 固件 | F.13，Legacy BIOS，USB Legacy Support 和 Serial port 开启。[原始 BIOS 照片整理](HP-Compaq-6730b.md#bios-设置快照)中 SATA 为 AHCI，**后来已改为 IDE，保持 IDE**，详见 [SATA 实测差异](HP-Compaq-6730b.md#1455-sata-实测差异) |
| 启动与数据 | 默认拔掉两只 U 盘从内置 SSD 启动。P1 为 PAVO-SYSTEM，P2 为 PAVO，挂在 /home。不要重复分区、格式化或放裸写标记。保留 `/home/user/hp1455/b` 和 `/home/user/hp146.bin` |
| 连接 | [HP COM1 → DB9 → USB 转 RS-232 → Windows COM3](HP-Compaq-6730b.md#串口实测)，115200、8N1、无流控。换 USB 口后重新确认 COM 编号 |
| 分工 | AI 在 Windows 采集日志、运行非交互命令、比对结果、传文件。机主负责插拔、用 balenaEtcher 刷盘、开关机、BIOS 和本地键盘或屏幕检查 |

**按当前状态选择入口。**

1. **已有采集器且 HP 在 pvsh**：找到该进程打印的 `Capture:` 目录，直接做[只读连通检查](#只读连通检查)。不要启动第二个采集器。只有旧日志目录时，先确认采集进程是否还活着。
2. **从内置 SSD 启动**：使用 `Build Output\archive\hp-20261231-204425-e0dfad4f` 启动采集，确认 Build ID 和数据 UUID 匹配。开机后也可连接，但无法补采之前的启动记录。日常调试不需要刷盘。旧 14.6 USB 镜像只识别 SINO 数据卷标，改名后可能回退只读，不要重新初始化数据卷。
3. **需要测试新代码或缺少匹配的镜像**：按下文构建、核对介质并请机主刷盘。仅执行已有系统命令时，无需例行重刷。

仅限可信的直连 RS-232 线。收到命令的一方会按普通 pvsh 权限运行命令，命令本身可以修改工作区。随机会话号和 CRC 用于识别陈旧或损坏的数据，不能验证对方身份。不要把端口转发到网络。普通、只采集和 ShellBridge 镜像不开启此服务。

## 在 Windows 10 启动采集

在仓库根目录打开 PowerShell。采集和远程操作需要 Windows PowerShell 5.1 和 Node.js，重新构建才需要项目工具链。以下命令只给单个 PowerShell 进程指定执行策略，不改系统策略。

**仅在需要新镜像时**执行构建，记下输出的完整 Build directory。

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote
~~~

**核对构建和端口**。将 `$build` 换成实际路径。下面的哈希检查只验证 Windows 上的镜像文件，不代表已经验证 U 盘内容。

~~~powershell
# 示例为 16.1 安装记录。按目标实际 Build ID 查询已保全的版本。
$build = node "Source Code/tools/archive-build.js" verify hp-20261231-204425-e0dfad4f
if ($LASTEXITCODE) { throw 'Check the exact installed build and original run' }
$meta = Get-Content -LiteralPath (Join-Path $build 'build.json') -Raw | ConvertFrom-Json
if (!$meta.remote -or !$meta.serialLog -or $meta.storagePolicy -ne 'HpWorkspace') { throw 'Wrong build' }
$image = Join-Path $build 'PAVONIS-hp.img'
if (!(Test-Path -LiteralPath $image)) { $image = Join-Path $build 'SINO-hp.img' }
if ((Get-FileHash -LiteralPath $image -Algorithm SHA256).Hash -ne $meta.bootImageSha256) { throw 'Image mismatch' }
$meta.buildId
(Resolve-Path -LiteralPath $image).Path
[IO.Ports.SerialPort]::GetPortNames()
~~~

刷机前先完成[卷标与恢复介质核验](Stage-14.12-C.md)。P2 卷标被拒时停止部署，禁止通过重新初始化绕过检查。

**需要刷盘时**，请机主把 Debian 恢复盘单独放好，只插入 PAVONIS 实验盘。用下列只读命令核对设备。两只盘都可能显示 Kingston DataTraveler 3.0，不能只认 E 盘、容量或型号。对照本机历史记录 `Build Output\hardware\stage14.4-20261229-163833-preflight\before.json` 中实验盘的序列号。无法唯一确认时先停下，让机主辨认。确认后把镜像绝对路径和目标设备发给机主，等 balenaEtcher 显示 Flash Complete 并通过校验。取消 Windows 格式化提示。

~~~powershell
Get-Disk | Where-Object BusType -eq 'USB' |
    Format-Table Number,FriendlyName,SerialNumber,Size,IsBoot,IsSystem
~~~

**启动监听**。以下以 COM3 为例。让[采集脚本](../serial.ps1)持续运行，保留这个窗口或终端会话，记下 `Capture:` 路径。不要在这里等脚本退出。

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\serial.ps1 -BuildDirectory $build -Port COM3 -Reconnect
~~~

看到 `Listening` 后，默认请机主拔掉两只 U 盘，直接从内置 SSD 开机。仅在测试单独刷好的实验镜像时，才请机主安全弹出实验盘并插到关机的 HP，开机轻按 Esc，按 F9 选择 USB Hard Drive 或 Kingston。等到 `pvsh:~ $`，确认工作区显示 `read-write`。如果是 `read-only`，可继续只读诊断，暂停写入。

## 只读连通检查

请在 PowerShell 当前窗口直接调用 `.\hardware.ps1`。如果执行策略阻止了这个可信脚本，可以在该窗口先运行 `Set-ExecutionPolicy -Scope Process Bypass -Force`。窗口关闭后设置失效。

不要用 Windows PowerShell 5.1 的 `powershell.exe -File` 再启动一层来传递含双引号的命令。引号可能在脚本收到参数前丢失，文件名里的 `>` 随后会被解释为重定向。需要核对时，在设置好下文的 `$run` 后先运行以下示例。`-Preview` 只返回参数，不连接设备。预览应完整保留双引号。

~~~powershell
.\hardware.ps1 -RunDirectory $run -Preview -Command 'cat "x>y"'
~~~

若命令失败或超时，已收到的输出保存在本轮目录的 `<会话号>.partial.stdout` 和 `.partial.stderr` 中。输出可能不完整，不能据此认定写入已完成。接收半帧后若主机超过一秒没有收到数据，下一批字节会重新按启动文本或新帧识别。主机调度长暂停也可能触发这一行为。

在同一 Windows 用户的第二个 PowerShell 窗口回到仓库根目录。把 `$run` 换成采集器实际打印的目录，注意它和 `$build` 用途不同。若 AI 每次调用都会启动新终端，需在每次调用中重新设置变量。

~~~powershell
$run = 'Build Output\hardware\替换为采集编号'
$manifest = Get-Content -LiteralPath (Join-Path $run 'manifest.json') -Raw | ConvertFrom-Json
$raw = .\hardware.ps1 -RunDirectory $run -Command 'pwd' -Json
$rc = $LASTEXITCODE
if (!$raw) { throw 'No response from collector' }
$r = $raw | ConvertFrom-Json
if ($rc -ne 0 -or $r.error -or $r.build -ne $manifest.buildId -or $r.truncated) { throw $raw }
$stdout = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stdout))
$stderr = [Text.Encoding]::UTF8.GetString([Convert]::FromBase64String($r.stderr))
if ($stdout.TrimEnd() -ne '/home/user' -or $stderr) { throw $raw }
$r | Select-Object build,generation,volume,exit,ms
~~~

实时连接只接受当前采集器生成的 `PAVONIS-<UUID>` 通道。旧采集记录用于离线回放，重新连接请重新启动采集器。

握手中的卷标识是目标构建预设的 UUID，只有通过内核检查并取得可写工作区后才会返回。它不证明启动介质或物理盘身份，不能替代部署前的离线核对。正常时 `exit` 为 0。可写卷的 `volume` 应为 `36801d74b8454b93a92f39c96308216a`。只读状态为 `readonly`。只有确认目标、卷和本次任务的写入范围后才上传或运行会改文件的命令。

## 执行命令与传文件

使用[宿主客户端](../hardware.ps1)，一次一个请求。先执行管道，预期只输出一行 `alpha`，退出码为 0。后面三行文件操作仅在需要传输时执行，先准备本地样本并选用未占用的目标名。

~~~powershell
.\hardware.ps1 -RunDirectory $run -Command 'echo alpha | grep alpha'
$LASTEXITCODE
.\hardware.ps1 -RunDirectory $run -Upload .\sample.bin -To /home/user/sample.bin
.\hardware.ps1 -RunDirectory $run -Command 'wc -c /home/user/sample.bin'
.\hardware.ps1 -RunDirectory $run -Download /home/user/sample.bin -To .\returned.bin
Get-FileHash .\sample.bin, .\returned.bin
~~~

若要直接在 HP 上创建文本文件，先确认本次会话为 read-write，且 `$run` 指向当前采集目录。下面的命令只在新目录创建成功后写入，预期输出 `hello`。若目录已存在，换一个新目录名并同步修改两处文件路径。

~~~powershell
.\hardware.ps1 -RunDirectory $run -Command 'mkdir demo1491 && echo hello > demo1491/note.txt && cat demo1491/note.txt'
~~~

每次请求独立启动 Ring 3 pvsh，从 /home/user 开始，stdin 立即 EOF。可以使用管道、列表和重定向。每路最多保留 65536 字节，超出继续排空，truncated 位 0、1 分别代表 stdout、stderr。命令期限 3000 个 tick，超时关闭该终端会话。不支持后台任务、交互编辑、镜像本地键盘或屏幕。仅远程子 Shell 收到远程 exit。安全停机仍在 HP 本地执行 exit 并等待 HP SAFE TO POWER OFF。

上传限 /home/user，下载限 /home/user 和 /boot。路径为 UTF-8，最多 4095 字节，每段最多 255 字节，无空段或点段。文件上限 1 MiB。已有目标默认拒绝，显式 -Replace 才替换。下载先在同目录独占创建临时文件，刷新关闭后发布，默认新建需要支持硬链接的 Windows 文件系统。上传使用 Stage、Publish、Commit。publication 为 0 表示没有发布，1 表示已发布且持久性未确认，2 表示已提交。断线后 unknown 时禁止自动重试命令、上传或 FIN。先等待 15 秒或重新握手，再下载核对 SHA-256，必要时安全冷启动验证。

加 -Json 获取机器可读结果，其中 stdout 和 stderr 为 Base64。采集目录下 wire.bin 保存接收字节，serial.bin 只保存分离出的日志，events.jsonl 记录偏移，frames.jsonl 记录双向帧元数据，requests.jsonl 和会话号命名的输出保存请求证据。按 Ctrl+C 结束采集后查看 serial.txt、analysis.json。采集资料可能包含私有文件和完整命令，勿提交。

## 故障处理与收尾

| 现场 | 操作 |
| --- | --- |
| COM 忙或命名管道连不上 | 检查端口编号、采集进程、Windows 用户和 Capture 目录。关闭自己重复打开的串口工具，勿结束来源不明的进程 |
| 有日志但握手失败 | 检查 `build.json` 的 `remote`、实际启动的镜像、DB9 和 `CONSOLE SHELL ready`。只采集版也能输出日志。不要向串口直接写 Shell 文本 |
| 工作区只读 | 核对 SATA 为 IDE，查看启动日志中的 P2 识别与 ext2 报错。保留现场，不自动修复、清盘或重新初始化 |
| 超时、拔线或崩溃 | 记录最后的请求、启动代次和日志。恢复连接后先运行只读检查。写入结果未知时先回读核对，不能盲目重发。若有 Panic，保留日志和对应构建符号 |

**停机顺序**：等当前操作结束，请机主在 HP 本地输入 `exit`。看到 `HP SAFE TO POWER OFF` 后才能长按电源关机。若显示 `HP STOP FAILED` 或没有安全提示，保留现场，先查日志。需要冷启动时保持采集器运行，从同一介质重新启动并核对新一代记录。全部结束后在采集窗口按 Ctrl+C。

交接时记录构建 ID、采集目录、实际执行的命令与结果、写入的文件和哈希、HP 电源状态及采集器是否仍在运行。没有实测的项目单独注明。以下固定验收流程只在需要复现实验时使用。

## 两次启动的实机记录

复核工具适用于这轮固定顺序的 15 个请求。使用独立的采集目录，保留 source.bin、warm.bin、cold.bin 和 about.txt。重新做写入实验要使用未占用的测试路径，不能直接覆盖上一轮持久化证据。

1. 远程执行 ps、free、`echo alpha | grep alpha`、`cat missing-hp-file`，下载原有 hp1455/b。
2. 上传含所有字节和模拟启动、Panic 文本的 4097 字节 source.bin 到 /home/user/hp146.bin。运行 `wc -c hp146.bin`，下载为 warm.bin，再无覆盖开关上传一次，预期 S_EXISTS。
3. 上传 512 KiB 到 /home/user/hp146-partial.bin。传输中拔掉 HP 侧 DB9，保持 Windows 适配器连接。等待客户端报告超时，在 HP 本地执行 pwd。接回 DB9，远程执行 pwd、尝试下载中断文件（预期 S_NOTFOUND），再下载 /boot/about.txt。
4. 本地 exit，等安全提示后关机。保留同一采集器和实验盘，冷启动，下载 hp146.bin 为 cold.bin，再执行 `wc -c hp146.bin`。本地安全停机，结束采集。

~~~powershell
node 'Source Code/tools/hardware/verify-remote.js' --list
node 'Source Code/tools/hardware/verify-remote.js' $run
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\test-summary.ps1 -ReportFile "$run\remote-report.json"
~~~

复核会重新生成 serial.txt、analysis.json 和 remote-report.json，保留原始串口与请求记录。

## v1 协议

固定小端。首尾 7e，内部 7e 和 7d 编码为 7d 后跟原字节异或 20。原文依次为版本 1、类型各 u8，flags u16，会话 u64，请求号和序号各 u32，长度 u16，最多 1024 字节载荷，末尾 IEEE CRC32 u32 覆盖头和载荷。CRC32("123456789") = cbf43926。枚举和样本见 src32/remote_wire.h、tools/hardware/link.js 与 tests/host/boot-remote.js。

* 每个操作前以随机非零会话和请求号 0 发送 HELLO。READY 回显会话和构建号、卷标识（两个 NUL 结尾字符串）、上限 u32。能力位 0、1、2 分别为命令、GET、PUT。日志用独立的 0 会话和请求号。早期、紧急和最终停机文本另行采集。
* 命令载荷 1–1023 字节。OUT、ERR 共用递增序号。DONE 含状态、进程退出原因、退出码和两路原始字节计数，各 32 位。仅 DONE 确认结果。连接忙时客户端应等待或失败退出。
* PUT、GET 的首帧为总长 u64（GET 填 0）、路径字节数 u16 和路径前缀，后续 PATH 帧继续路径。PUT 位 0 允许替换。ACK 载荷为下一偏移 u64，GET 打开时返回长度。DATA 载荷为偏移 u64 和最多 1016 字节。按序逐块确认，2 秒可重发同一数据块，最多 3 次。FIN 含总长 u64 和整文件 CRC32。RESULT 依次为状态 i32、长度 u64、CRC32、发布状态 u32。上传仅在 FIN 校验通过后发布。总期限 10 分钟。

## HP 数据卷异常时如何处理

若只读启动时看到 `Data disk damaged or unclean`，先记录串口原因。`HP P2 unclean` 表示文件系统未干净卸载。UUID、卷标、磁盘身份或布局不符时先查明原因，不能用改卷标、格式化或自动修复来绕过检查。

1. 等安全停机提示后关机，从独立 Debian 恢复盘进入维护环境。若无法安全停机，先保留现场。确认恢复环境有 `e2fsck` 和 `blkid`，缺少工具时先加载对应组件。
2. 用 `blkid -t UUID=36801d74-b845-4b93-a92f-39c96308216a -o device` 查找数据卷。只有唯一匹配时才继续。核对父盘为预期的 P3-512，序列号与本地记录一致，P2 起始 LBA 为 2097152、长度为 2097152 个 512 字节扇区。检查 `/proc/mounts` 和 `/proc/swaps`，确认卷未挂载且未用作交换区。
3. 将 `P2` 设为刚核实的分区路径，先运行 `e2fsck -fn "$P2"` 只读检查。保留检查输出，在独立设备完整备份 P2 并核对摘要。
4. 仅在机主明确授权修复该分区后，运行 `e2fsck -f "$P2"` 并逐项审核。再运行 `e2fsck -fn "$P2"`，确认退出码为 0、文件系统干净且兼容，再刷新、关机并从 SSD 启动。若仍有错误，保留备份并停止写入。

## 应用安装

16.1d 的远程开发版使用部署协议 2。先确认采集器与构建 ID。旧端缺少协议 2 时停止安装。普通 GET、PUT 仍只访问原来授权的路径，保留 1 MiB 上限。仅使用可信的直连串口。

`$run` 为活动采集目录，`$app` 和 `$next` 分别是 hello-dev 两个独立构建的输出目录。每个目录都要有 manifest.json 和同名 .xqtb。构建时用当前系统构建目录的 sdk 作为 --sdk 参数。保留原始制品与符号，记录操作 ID。以下示例假定 hello-dev 尚未安装。16.1 实机验收后已存在该名称，请先用 -Versions hello-dev 查询代次，或另建独立名称。

~~~powershell
.\hardware.ps1 -RunDirectory $run -Capabilities -Json
$id = [guid]::NewGuid().ToString('N')
.\hardware.ps1 -RunDirectory $run -Install $app -OperationId $id -Json
.\hardware.ps1 -RunDirectory $run -Inspect $id -Json
.\hardware.ps1 -RunDirectory $run -Versions hello-dev -Json
~~~

收到 Windows 确认提示后，在 HP 键盘按 Ctrl+G 查看受信页面。核对动作、名称、当前选择、代次和完整 SHA-256。批准按 Ctrl+Y，拒绝按 Esc。未打开确认页时 Ctrl+C 由前台作业处理。修复版确认页显示 Ctrl+C job，此时 Ctrl+C 会关闭页面并交给原前台作业，请求仍在原期限内等待，可再按 Ctrl+G。其余按键不作决定。实机旧构建 e0dfad4f 的页面仍显示 Other key reject，打开后非批准键都会拒绝。约两分钟未决定或会话被替换时取消。远程请求不能自批。安装不会启动程序或设为服务。交互程序在 HP 上输入 `/installed/hello-dev.xqtb`。短命令可用 `-Command '/installed/hello-dev.xqtb'`。

### 候选、切换、回退与卸载

每次先查 -Versions，检查 generation、selected、versions 和 instances。generation 是操作代次，revision 是安装该版本时产生的代次。两者在选版后可能不同。以下示例假定每步均成功且没有其他写者。

~~~powershell
.\hardware.ps1 -RunDirectory $run -Install $next -Candidate -ExpectedGeneration 1 -Json
.\hardware.ps1 -RunDirectory $run -SelectApp hello-dev -Revision 2 -ExpectedGeneration 2 -Json
.\hardware.ps1 -RunDirectory $run -SelectApp hello-dev -Revision 1 -ExpectedGeneration 3 -Json
.\hardware.ps1 -RunDirectory $run -Versions hello-dev -Json
~~~

省略 -Candidate 可安装并立即选用。选择只影响新启动，已经运行的进程保留原版本。回退与选版使用同一操作。-Uninstall hello-dev -ExpectedGeneration 4 会在另一次本机确认后撤销该名称的全部版本，不删除普通用户文件。当前 PID 不会被强制终止。卸载记录保留，之后重新安装也必须传入最新代次。

ACK 只确认收到的偏移。最终回执的 active、committed、removed 分别表示当时已选用、只提交候选和已撤销。-Inspect 返回历史结果，-Versions 返回当前状态及清洁重启时的选择。丢失最终响应先查原 ID。rejected 需用新 ID 重传。结果不明时禁止自动重放。成功操作可在同一镜像重启后查询。拒绝和中断的内存回执仅限本次启动。

### 部署协议 2

HELLO 和 READY 保留原格式。类型 18 查询能力，19 提交安装或管理请求，20 按 ID 查询，21 返回回执，22 提示本机确认，23 和 24 分页读取历史与进程。类型 18 返回启动标记 u64，随后为容量、块长、能力位集、版本、机器号和 Note ABI 六个 u32。i386 静态 ELF32 的机器号为 3，能力位从低到高为 streams、files-v2、terminal、threads。TSC 标记仅用于区分启动实例。

类型 19 使用 api.h 的 180 字节 InstallManifest。命令仅带逻辑名称和元数据，P2 名称由目标生成。每包最多 1016 字节内容，另有 8 字节偏移。每次等候 2.5 秒，最多重试 3 次，目标约 15 秒无进展时终止。重复块必须与前次一致。FIN 核对长度和累计 CRC，授权后内核核对 SHA-256、ELF32 和 Note。中断后不复用暂存进度。

容量估计取用户映像窗口、空闲内存一半和 P2 预算的最小值。P2 扣除保留块，留出 16 个目录及元数据块，再按 63/128 分配，留出间接块和另一份文件。实际写入和装载仍可能失败。会话内存回执预算为首次查询时空闲物理内存的 1/1024。耗尽后新事务返回 S_LIMIT，不驱逐旧回执。

### 信任与维护边界

远程构建生成独立的目录认证密钥。必须保护镜像、内核与构建输出。该机制防止只具有数据卷写权限的进程伪造授权，不防持有镜像密钥的攻击者，也不能检测整卷离线回放。更换远程系统镜像前须保留原镜像和制品，新密钥不能恢复旧目录。记录认证失败、保留文件损坏或 P2 不可用时关闭安装视图，保留原系统 Shell。不要手工覆盖 .pavonis-state 或 .pavonis-* 文件。
