# VFS 目录授权专项

对应 `src32/vfs/authority.h/cpp`、纯 FS_* 权利委派判定，以及目录/文件/系统来源边界。9.2 授权开发、委派或可信来源判定变化时启用。共 3 个契约 ID：vfs.authority.superuser、vfs.authority.delegation、vfs.authority.layers；不验证尚未接入的 v2 syscall 或真实 ext2。

仓库根目录 PowerShell：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/authority/test-authority.js' --list
node 'Source Code/tests/development/vfs/authority/test-authority.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本次vfs-authority目录>/authority-report.json'
```

由驱动用 C++17 和 `-Wall -Wextra -Werror` 直接编译正式 VFS/authority 实现；只替换宿主分配器和脚本后端，不复刻授权逻辑，不需要 VM/ISO/数据盘。内部断言覆盖其他 UID/GID 与 0000 元数据、FS_* 矩阵、同对象权利收缩/显式 DELEGATE、子目录和挂载边界、真实核心 rename 后的祖先移动、文件硬链接、只读/不支持分层、CAP_HOME 种子授权和可信系统程序节点/版本。

产物在 `Build Output/dev/runs/vfs-authority-*/`：authority.exe、build.log、output.log、authority-report.json，失败另写 failure.log。成功只通过本次精确报告读摘要，失败才查对应日志。

对既有 filesys_acquire_directory 的权利判定有修改时，按模块指南另选 files 2、policy 2；交互委派路径受影响时选 interactive 1。这些真实 Ring 3 测试覆盖 RunSpec/interactiveStart 的 acquisition 和 SYS_START_DIRECTORY；宿主专项不声称自己执行了现有 task/syscall。统一入口显式选组、先 -List、共用其本次构建；不隐式调用业务套件。

整个 9.2 完成后与 prepare/cleanup 覆盖一起迁入稳定 VFS 宿主专项，保留 3 个 ID，删除临时驱动/目录说明和活动登记，不自动加入 core。
