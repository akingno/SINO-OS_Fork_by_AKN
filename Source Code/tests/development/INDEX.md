# 当前临时测试

仅登记仍在开发或调查的功能。AI 根据本次模块读取相应条目，不扫描或执行其他目录；完整规则见 [README.md](README.md)。

| 模块 / 功能 | 命令（仓库根目录） | 数量 | 启用与收尾 |
| --- | --- | ---: | --- |
| [有界块设备与卷视图](vfs/boundary/README.md) | `node 'Source Code/tests/development/vfs/boundary/test-vfs.js' --group block`（加 `--list` 预览） | 3 | 卷几何、字节范围、LBA28/批次/对齐和 I/O 错误边界变化时启用；9.4 完成后与 selection/isolation 审核归属，block 的长期边界覆盖提升稳定 VFS，删除临时入口/登记 |
