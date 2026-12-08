# 当前临时测试

仅登记仍在开发或调查的功能。AI 根据本次模块读取相应条目，不扫描或执行其他目录；完整规则见 [README.md](README.md)。

VFS reference/path/range/authority/prepare/cleanup 已整理为稳定 [VFS 宿主专项](../host/vfs/README.md)，保留契约 ID，不保留开发转发入口。

| 模块 / 功能 | 命令（仓库根目录） | 数量 | 启用与收尾 |
| --- | --- | --- | --- |
| [VFS 目录 v2](vfs/directory/README.md) | `node 'Source Code/tests/development/vfs/directory/test-directory.js'`（加 `--list` 预览） | 3 | 目录 v2 布局/编码/解码/续读开发时启用；9.3 完成后与 SDK/client 整理到稳定 VFS 专项，保留 dirabi ID 并删除临时入口和登记 |
