# 当前临时测试

仅登记仍在开发或调查的功能。AI 根据本次模块读取相应条目，不扫描或执行其他目录；完整规则见 [README.md](README.md)。

| 模块 / 功能 | 命令（仓库根目录） | 数量 | 启用与收尾 |
| --- | --- | --- | --- |
| [VFS 引用与观察](vfs/references/README.md) | `node 'Source Code/tests/development/vfs/references/test-references.js'`（加 `--list` 预览） | 6 | 新核心引用、后端操作表或观察协议变化时启用；9.1 完成时与 path/range 覆盖一起整理到稳定 VFS 专项，保持 ID，不加入 legacy 套件 |
| [VFS 路径与固定挂载](vfs/paths/README.md) | `node 'Source Code/tests/development/vfs/paths/test-paths.js'`（加 `--list` 预览） | 4 | 路径 walker、挂载拓扑或目录修改前检查变化时启用；9.1 完成时与 reference/range 一起整理为稳定专项并保留 ID |
