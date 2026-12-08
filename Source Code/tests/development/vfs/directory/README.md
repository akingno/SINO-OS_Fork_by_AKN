# VFS 目录 v2 专项

验证 `src32/vfs/directory.cpp`、api.h 的 40/24 字节布局以及 `user/directory_v2.h` 的安全迭代与有界重试。直接执行正式 VFS/request/编解码，不复制另一套枚举器。目录 v2 ABI、编码、预算、续读或 SDK 记录校验变化时启用，共 3 项：vfs.dirabi.layout、paging、mutations。

仓库根目录执行：

```powershell
node 'Source Code/tests/development/vfs/directory/test-directory.js' --list
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/development/vfs/directory/test-directory.js'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-dirabi-<本轮>/dirabi-report.json'
```

先以 `-m32 -march=i386 -ffreestanding` 编译生产声明及 SDK 助手并静态断言，再宿主编译/执行正式实现。无需 ISO/VM/数据盘；产物及精确 JSON 在 `Build Output/dev/runs/vfs-dirabi-*`。新增内核单元另做 BuildOnly；后端接口、请求接入的追加验证按 TESTING.md，不借旧 legacy files 验证本核心。真实 ext2 cookie 校正及正式 syscall/uaccess 接入仍在 Stage 10。

9.3 完成后与 SDK/client 迁入稳定 VFS 专项，保留 3 个 ID，删除本临时入口和登记。
