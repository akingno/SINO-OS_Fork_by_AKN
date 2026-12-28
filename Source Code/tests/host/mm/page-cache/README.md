# 文件页缓存专项

按改动选择一个入口。均使用同源码 ShellBridge 构建、独立私有 VM 和测试盘。普通内核不带探针。这些专项不加入默认 core。

| 入口 | 项数 | 检查 | 报告前缀 |
| --- | ---: | --- | --- |
| test | 6 | AVL、身份、SLRU、全持有时分池回收和预算不足、无等待 | page-cache |
| system | 5 | 不可变卷加载、冷热读取、等待、故障及旁路 | system-cache |
| pressure | 6 | 1024 MiB 回退、1012 MiB 纯低端、4096 MiB 元数据和准入 | cache-pressure-1024、cache-pressure-1012、cache-pressure-4096 |
| writable | 7 | 双句柄、截断、改名删除、Stage、复用、部分写和并发 | writable-cache |
| large-read | 1 | 按需单独测量大文件顺序读，不加入日常验收 | large-read |

```powershell
$root = 'Build Output/dev/runs/<本轮 ShellBridge 构建编号>'
node 'Source Code/tests/host/mm/page-cache/writable.js' --list
node 'Source Code/tests/host/mm/page-cache/writable.js' $root
.\test-summary.ps1 -ReportFile "$root/writable-cache-report.json"
```

原 pressure 的 pinned 合入 test 的 pins。两种小内存 VM 共用低端回收步骤，仍分别断言高端额度。硬链接共享写入与并发写、部分写使用同一对别名，关闭重开命中只在真实卷核对。

大文件测量用 `large-read.js`，先 `--list`，再传本轮 ShellBridge 构建目录。用 `test-summary.ps1 -ReportFile` 核对 `large-read-report.json`，测量表为同目录 `large-read-measurements.md`。在 4096 MiB VM 中按 64 KiB 顺序读 16 MiB 非稀疏文件（测试卷 ext2 块 1 KiB、缓存页 4 KiB），每 2 MiB 重开一次，逐段核对校验和。计时仅覆盖 VFS read_at，按客户机校准的 TSC 换算，保留宿主和 QEMU 缓存。旁路、冷读、热读各三轮，另在 4 MiB 内容上限下连续扫描两次。只断言数据和读取计数，不设速度门槛。

脚本名后、构建目录或 `--list` 前加 `--4k` 可单独测 4 KiB 块（1 项），生成 `large-read-4k-report.json` 与 `large-read-4k-measurements.md`。同一块大小用报告的 imageHash 核对初始盘一致。设备计数仅采集 IDE 1 的读命令、搬运扇区、数据就绪 IRQ 和完成队列实际睡眠。文件系统计数分开记录逻辑内容块、内容卷读及其长度分布和元数据卷读。当前夹具全部整块读，每次卷读一条命令。按 64 KiB 请求、间接索引和块组边界分段，1 KiB 块完整扫描应有 322 次内容卷读（190 次满长）、571 次元数据读，4 KiB 块分别为 260 次（252 次满长）、451 次。READ MULTIPLE 每组 16 扇区时逐条命令向上取整，含元数据的就绪 IRQ 分别为 2685、2499。分组未启用或中途降级须失败，完成队列实际睡眠独立报告。夹具布局变化时须重新独立核算。

其他入口替换脚本名及报告前缀。pressure 分三份报告，分别核对。writable 的 handles 在真实 ext2 上比较四页冷读、热读及关闭重开；truncate、names 和 stage 使用同一私有卷。硬链接别名、复用和重新挂载、部分写、故障及并发等待由可控后端复现，使用正式节点锁和缓存。跨重启内容另由 persistence 验收。
