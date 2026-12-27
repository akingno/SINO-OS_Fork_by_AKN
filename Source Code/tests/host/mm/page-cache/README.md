# 文件页缓存专项

按改动选择一个入口。均使用同源码 ShellBridge 构建、独立私有 VM 和测试盘。普通内核不带探针。这些专项不加入默认 core。

| 入口 | 项数 | 检查 | 报告前缀 |
| --- | ---: | --- | --- |
| test | 6 | AVL、身份、SLRU、持有与无等待 | page-cache |
| system | 5 | 不可变卷加载、冷热读取、等待、故障及旁路 | system-cache |
| pressure | 7 | 1024 MiB 回退、1012 MiB 纯低端、4096 MiB 元数据和准入 | cache-pressure-1024、cache-pressure-1012、cache-pressure-4096 |
| writable | 7 | 双句柄、截断、改名删除、Stage、复用、部分写和并发 | writable-cache |

```powershell
$root = 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>'
node 'Source Code/tests/host/mm/page-cache/writable.js' --list
node 'Source Code/tests/host/mm/page-cache/writable.js' $root
.\test-summary.ps1 -ReportFile "$root/writable-cache-report.json"
```

其他入口替换脚本名及报告前缀。pressure 分三份报告，分别核对。writable 的 handles 在真实 ext2 上比较四页冷读、热读及关闭重开；truncate、names 和 stage 使用同一私有卷。硬链接别名、复用和重新挂载、部分写、故障及并发等待由可控后端复现，使用正式节点锁和缓存。跨重启内容另由 persistence 验收。
