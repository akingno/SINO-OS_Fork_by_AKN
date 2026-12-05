# VFS 路径与固定挂载专项

模块为 `src32/vfs/path.cpp`、`mount.cpp` 及相应公共/后端接口，契约见 [vfs-core.md](../../../../docs/vfs-core.md)。在分量 walker、挂载拓扑或目录修改前检查变化时执行；实际修改分派、用户目录权利及 ext2 不属于本专项。

共 4 个用例：`vfs.path.components`、`vfs.path.mounts`、`vfs.path.names`、`vfs.path.failure`。内部断言覆盖绝对/相对边界、最终名称分离、嵌套挂载与覆盖隔离、完整 255 字节名称及 4095 字节路径、分配/后端失败归还、目录循环和父链预算、直接引用与祖先移动后的句柄边界。

从仓库根目录执行：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/paths/test-paths.js' --list
node 'Source Code/tests/development/vfs/paths/test-paths.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本次vfs-path目录>/path-report.json'
```

驱动使用 GCC C++17 和 `-Wall -Wextra -Werror` 直接编译正式 mount/node/path/observation 实现；替换的只有宿主分配器和脚本后端，不复刻 walker。不需要 ISO、QEMU 或数据盘，不调用其他业务套件。产物在 `Build Output/dev/runs/vfs-path-*/`，包括 paths.exe、build.log、output.log、path-report.json；失败写 failure.log。成功只读本次精确报告的摘要，失败才看对应日志。

挂载/引用生命周期也发生变化时，另选 references 的 6 项并分别预览/读取报告；只修改 walker 不默认重跑引用组。新增内核编译单元执行 BuildOnly，仅接入实际初始化路径时追加普通启动。9.1 的节点/路径/范围边界全部完成后，合并为稳定 VFS 宿主专项，保留 4 个 ID，删除本临时目录和活动登记，不加入 legacy 回归或自动加入 core。
