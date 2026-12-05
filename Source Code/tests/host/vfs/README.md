# VFS 宿主专项

直接编译正式 `src32/vfs/{mount,node,path,observation,io}.cpp`，替换的只有宿主分配器和脚本后端；不复刻核心行为，不验证 legacy syscall、真实 ext2 或硬件掉电恢复。三个组保留同一契约 ID，不加入统一 core/legacy 回归；16 项独立用例不改变统一注册表的 258 项数量。

| 选择 | 数量 | 固定 ID 与覆盖 |
| --- | ---: | --- |
| reference | 6 | `vfs.reference.*`：别名、寿命、失败、耗尽、观察交接、冲突；test-references.cpp |
| path | 4 | `vfs.path.*`：分量、挂载、原始字节名称、失败/循环/深度；test-paths.cpp |
| range | 6 | `vfs.range.*`：大偏移、范围、错误、修改、发布身份、打开目标；test-ranges.cpp |

从仓库根目录 PowerShell 执行，必须显式选择一组：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/host/test-vfs.js' range --list
node 'Source Code/tests/host/test-vfs.js' range
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本次vfs-range目录>/range-report.json'
```

reference/path 的预览和执行只需替换组名。驱动以 GCC C++17、`-Wall -Wextra -Werror` 编译本组及正式核心；无需 ISO、QEMU 或数据盘，不隐式执行其他组。产物为 `Build Output/dev/runs/vfs-<group>-*/vfs.exe`、build.log、output.log 和 `<group>-report.json`，失败另写 failure.log。成功只看本次精确报告的摘要，失败才看对应日志。

范围组的内部断言包括超过 4 GiB 的 sparse 文件、64 KiB 单次上限、零长度与溢出、EOF/短读/洞/错误/超量返回、部分修改版本、创建结果预留与无后置分配、跨挂载/目录保护、UID/GID/mode 继承、旧硬链接与读句柄、观察冲突、发布 I/O 后可见性和 commit 失败/重试/历史确认。脚本后端的最后 forget 只登记预备清理任务，显式 drain 才完成清理，避免把隐式磁盘销毁当成合法 release。

按 [模块指南](../../TESTING.md) 选择。只改范围分派默认 range 6 项；引用/后端契约变化加 reference 6 项，命名空间修改检查变化加 path 4 项。新增内核单元做 BuildOnly，仅进入启动初始化时追加普通启动；不因新核心而运行旧 files/persistence。未来用户态/真实磁盘路径在其接入阶段另外验证。
