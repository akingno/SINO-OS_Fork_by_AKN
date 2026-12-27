# MM 文件页缓存基础

系统卷与加载器改动启用独立 5 项，覆盖冷/热启动、并发读、小读补齐、故障前缀和缓存分配失败。共用本轮 ShellBridge 及下述收尾条件。

```powershell
node 'Source Code/tests/development/mm/page-cache/system.js' --list
node 'Source Code/tests/development/mm/page-cache/system.js' 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>/system-cache-report.json'
```

11.5 基础及后续接口调整时显式启用。6 项检查两级身份、AVL、页所有权、SLRU、持有与无等待探测。根目录运行：

```powershell
node 'Source Code/tests/development/mm/page-cache/test.js' --list
node 'Source Code/tests/development/mm/page-cache/test.js' 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>/page-cache-report.json'
```

复用同源码 regression.ps1 -Suite process 或 -BuildOnly 的构建和独立私有 VM。普通镜像无探针。11.5 完成时将有效断言合入稳定 MM 专项，清理重复探针及活动登记。
