# SINO 14.6 双机开发

仅限可信的直连 RS-232 线。收到命令的一方会按普通 gsh 权限运行命令，命令本身可以修改工作区。随机会话号和 CRC 用于识别陈旧或损坏的数据，不能验证对方身份。不要把端口转发到网络。普通、只采集和 ShellBridge 镜像不开启此服务。

## Windows 10

在仓库根目录执行下列命令。每行只给当前 PowerShell 进程指定执行策略。需要 Windows PowerShell 5.1、Node 和项目构建环境。HP 保持 IDE，使用 [14.5.5 已准备的 P2](Stage-14.md#1455-实施与交接)。禁止重复准备裸写标记。

~~~powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly -HpWorkspace -SerialLog -DebugLog -Remote
$build = 'Build Output\dev\runs\hp-替换为本轮编号'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\serial.ps1 -BuildDirectory $build -Port COM3 -Reconnect
~~~

将对应的 SINO-hp.img 写到实验 U 盘。看到 Listening 后再从 USB 启动 HP。另开窗口，填写采集器打印的 Capture 路径。一个端口只开一个采集器，使用当前用户的命名管道，一次处理一个请求。

~~~powershell
$run = 'Build Output\hardware\替换为采集编号'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\hardware.ps1 -RunDirectory $run -Command 'echo alpha | grep alpha'
$LASTEXITCODE
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\hardware.ps1 -RunDirectory $run -Upload .\sample.bin -To /home/user/sample.bin
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\hardware.ps1 -RunDirectory $run -Command 'wc -c /home/user/sample.bin'
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\hardware.ps1 -RunDirectory $run -Download /home/user/sample.bin -To .\returned.bin
Get-FileHash .\sample.bin, .\returned.bin
~~~

每次请求独立启动 Ring 3 gsh，从 /home/user 开始，stdin 立即 EOF。可以使用管道、列表和重定向。每路最多保留 65536 字节，超出继续排空，truncated 位 0、1 分别代表 stdout、stderr。命令期限 3000 个 tick，超时关闭该终端会话。不支持后台任务、交互编辑、镜像本地键盘或屏幕。仅远程子 Shell 收到远程 exit。安全停机仍在 HP 本地执行 exit 并等待 HP SAFE TO POWER OFF。

上传限 /home/user，下载限 /home/user 和 /boot。路径为 UTF-8，最多 4095 字节，每段最多 255 字节，无空段或点段。文件上限 1 MiB。已有目标默认拒绝，显式 -Replace 才替换。下载先在同目录独占创建临时文件，刷新关闭后发布，默认新建需要支持硬链接的 Windows 文件系统。上传使用 Stage、Publish、Commit。publication 为 0 表示没有发布，1 表示已发布且持久性未确认，2 表示已提交。断线后 unknown 时禁止自动重试命令、上传或 FIN。先等待 15 秒或重新握手，再下载核对 SHA-256，必要时安全冷启动验证。

加 -Json 获取机器可读结果，其中 stdout 和 stderr 为 Base64。采集目录下 wire.bin 保存接收字节，serial.bin 只保存分离出的日志，events.jsonl 记录偏移，frames.jsonl 记录双向帧元数据，requests.jsonl 和会话号命名的输出保存请求证据。按 Ctrl+C 结束采集后查看 serial.txt、analysis.json。采集资料可能包含私有文件和完整命令，勿提交。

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
