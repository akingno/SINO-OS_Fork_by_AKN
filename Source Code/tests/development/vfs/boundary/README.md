# 块设备与卷边界专项

验证正式 `src32/fs/block_device.cpp` 的卷视图与ATA适配、`vfs/volume.cpp` 的运行时发现/选择/归属和旧卷准入。宿主只替换单扇区设备回调，不重写核心或访问实际磁盘。block组3项，selection组4项，分别显式选择，不隐式执行另一组。

仓库根目录 PowerShell：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group block --list
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group block
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group selection --list
node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group selection
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-block-<本轮>/block-report.json'
```

GCC C++17 编译真实 C++ 单元，无需 ISO/VM/数据盘。宿主 sparse/脚本设备检查确切调用的 LBA、只读与未调用路径、对齐/批次、部分成功及真实 ATA 布尔错误的映射；不声称模拟了 ATA 电气时序、磁盘持久性或 ext2。新增内核单元另做 `dev.ps1 -BuildOnly`，仅实际接入启动/旧存储时才按 TESTING.md 追加对应验证。

selection固定ID为 `vfs.selection.explicit/overlap/no-format/identity`：覆盖MBR/裸卷、容量/槽位变化、损坏布局拒绝、区间归属/有限代数、IDE0旧准入和ext标记保护、只读probe、有效UUID/重复/无匹配/无UUID及格式容量限制。显式/无格式化用例也调用真实vm-volumes.js，验证隔离配置、可变大小/IDE1或3、逗号路径、QMP映射/只读校验、未知卷不写镜像。标记/ProbeInfo仅为脚本报告，不是完整ext2。

产物在 `Build Output/dev/runs/vfs-<group>-*`：vfs.exe、build.log、output.log、`<group>-report.json`，selection工具断言另使用本轮私有稀疏镜像；失败写failure.log，成功只读精确JSON摘要。旧卷准入改动追加persistence4，VM映射/身份改动追加vm-config4；共用同一构建，不隐式执行其他业务。当前不支持isolation/--build-dir；9.4 C接入现有ShellBridge私有VM。9.4收尾保留长期边界ID并迁入稳定覆盖，10.2删除旧槽位专用断言和临时入口/活动登记。
