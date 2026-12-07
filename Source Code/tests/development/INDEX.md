# 当前临时测试

仅登记仍在开发或调查的功能。AI 根据本次模块读取相应条目，不扫描或执行其他目录；完整规则见 [README.md](README.md)。

VFS 引用、路径与范围覆盖已整理为稳定 [VFS 宿主专项](../host/vfs/README.md)，不再保留开发转发入口。

| 模块 / 功能 | 命令（仓库根目录） | 数量 | 启用与收尾 |
| --- | --- | --- | --- |
| [VFS 目录授权](vfs/authority/README.md) | `node 'Source Code/tests/development/vfs/authority/test-authority.js'`（加 `--list` 预览） | 3 | 9.2 授权开发、委派或可信来源判定变化时启用；整个 9.2 完成后与 prepare/cleanup 一起整理到稳定 VFS 专项，保留 ID 并删除临时入口和登记 |
| [VFS 请求准备](vfs/prepare/README.md) | `node 'Source Code/tests/development/vfs/prepare/test-prepare.js'`（加 `--list` 预览） | 3 | 请求准备/重放边界、结果资源预留或输出发布变化时启用；整个 9.2 完成后与 authority/cleanup 一起整理到稳定 VFS 专项，保留 ID 并删除临时入口和登记 |
