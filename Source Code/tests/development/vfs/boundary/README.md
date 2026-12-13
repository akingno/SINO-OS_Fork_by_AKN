# 块设备与卷边界专项

验证正式 `src32/fs/block_device.cpp` 的卷视图与 ATA 适配，替换的只有单扇区设备回调/底层端口驱动。宿主不复写范围换算或卷实现，不读取、写入实际磁盘；当前 block 组3项：vfs.block.geometry、capability、errors。卷几何、LBA28/批次/对齐、部分传输与错误传播变化时启用。

仓库根目录 PowerShell：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group block --list
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group block
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-block-<本轮>/block-report.json'
```

GCC C++17 编译真实 C++ 单元，无需 ISO/VM/数据盘。宿主 sparse/脚本设备检查确切调用的 LBA、只读与未调用路径、对齐/批次、部分成功及真实 ATA 布尔错误的映射；不声称模拟了 ATA 电气时序、磁盘持久性或 ext2。新增内核单元另做 `dev.ps1 -BuildOnly`，仅实际接入启动/旧存储时才按 TESTING.md 追加对应验证。

产物在 `Build Output/dev/runs/vfs-block-*`：vfs.exe、build.log、output.log、block-report.json；失败写 failure.log，成功只读精确 JSON 摘要。当前不支持 selection/isolation 或 --build-dir，不用占位测试冒充后续能力。9.4 B/C 在同一目录补齐卷发现与私有 VM 组；9.4 收尾保留长期 block 边界ID并迁入稳定 VFS，删除此临时入口及活动登记。
