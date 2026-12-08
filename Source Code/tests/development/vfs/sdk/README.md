# VFS 文件 v2 与 SDK 专项

验证共享 FileIoV2/FileStatV2/StageSpecV2/CommitInfoV2、正式请求 codec/执行器与 SDK Client；通过宿主地址映射传输层调用同一实现，不另写文件分派或 SDK。共 5 项：vfs.sdk.versions、names、ranges、identity、stage-token。

仓库根目录执行：

```powershell
node 'Source Code/tests/development/vfs/sdk/test-sdk.js' --list
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/sdk/test-sdk.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-sdk-<本轮>/sdk-report.json'
```

先以 i386 freestanding 编译共享布局及实际 sdk.h 包装，再宿主运行正式 codec/VFS/SDK。无需 ISO/VM/数据盘，产物在 `Build Output/dev/runs/vfs-sdk-*`。新增内核单元另做 BuildOnly；后端和请求/路径变化按 TESTING.md 追加直接相关组。真实 uaccess/页表重入及 ext2 大文件读写在 Stage 10 验证，不能以此组替代。

整个 9.3 完成后与 dirabi/client 合并到稳定 VFS 专项，保留 5 个 ID，删除临时入口和登记。
