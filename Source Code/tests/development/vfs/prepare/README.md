# VFS 请求准备专项

模块为 `src32/vfs/request.h/cpp`。直接编译正式执行器、授权与 VFS 核心，用脚本后端及用户内存/Object 适配器验证准备、执行、输出和重入边界，不实现另一套 syscall switch，不声称验证真实页表 OOM。

准备顺序、重放准入、句柄重验、输出发布或结果资源预留变化时启用，共 3 项（内部故障点断言不另计数）：before-effects、revalidate、output-contract。

仓库根目录执行：

```powershell
node 'Source Code/tests/development/vfs/prepare/test-prepare.js' --list
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/prepare/test-prepare.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-prepare-<本轮>/prepare-report.json'
```

宿主编译无需 ISO/VM/磁盘，产物和精确 JSON 在 `Build Output/dev/runs/vfs-prepare-*`。新增内核单元另做 BuildOnly；仅实际初始化变化才加普通启动。真实 syscall/uaccess 接入时按 TESTING.md 追加受影响模块。

整个 9.2 完成后，与 authority/cleanup 一起迁入稳定 VFS 专项，保留契约 ID，删除临时入口与活动登记。10.1/10.2 还须经真实 syscall 注入准备 OOM→恢复→重入，不能以本组代替。
