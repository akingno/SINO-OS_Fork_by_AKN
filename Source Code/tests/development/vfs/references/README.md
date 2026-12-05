# VFS 引用与观察专项

模块为 `src32/vfs/{mount,node,observation}.cpp`，构建时同时链接 mount 所依赖的 path.cpp；契约见 [vfs-core.md](../../../../docs/vfs-core.md)。在新核心引用、计数器、后端操作表或观察逻辑变化时执行；不用于验证 legacy 文件 syscall、实际磁盘 publish 或 ext2。

共 6 个用例：aliases、lifetime、failure、exhaustion、observation、guard-change，ID 前缀为 `vfs.reference.`。内部断言包含 160 个同时活节点、64 位 key/大小、挂载登记/节点获取失败归还、引用及身份/版本耗尽、目录版本、readonly/可选操作，以及 stage 观察引用保活与名称绑定复核。

从仓库根目录执行：

```powershell
# 与其他宿主测试共用 host-tools；未配置环境变量时先指定 GCC/Binutils。
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/references/test-references.js' --list
node 'Source Code/tests/development/vfs/references/test-references.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本次输出的vfs-reference目录>/reference-report.json'
```

由驱动用 C++17 直接编译正式实现，替换的只有宿主分配器和脚本后端；不需要 ISO、QEMU 或数据盘。测试构建器仍启用 `-Wall -Wextra -Werror`，不支持额外选择或隐式全量。产物位于 `Build Output/dev/runs/vfs-reference-*/`，包含 references.exe、build.log、output.log、reference-report.json；失败时另写 failure.log。成功只查本次精确报告的摘要，失败才查看对应日志。

9.1 整个节点/路径/范围边界完成后，与 path/range 专项一起整理为稳定 VFS 宿主覆盖，保留 6 个契约 ID；删除重复断言与本临时目录的活动登记，不加入 legacy 文件套件，也不自动加入 core。
