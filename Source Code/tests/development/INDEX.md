# 当前临时测试

- [mm/page-cache 压力回收](mm/page-cache/README.md) · `node 'Source Code/tests/development/mm/page-cache/pressure.js' '<ShellBridge 构建目录>'`，7 项，先用 `--list`。分池回收、预算和后台准入变化时启用，11.5 收尾并入稳定专项。

- [mm/page-cache 系统卷](mm/page-cache/README.md) · `node 'Source Code/tests/development/mm/page-cache/system.js' '<ShellBridge 构建目录>'`，5 项，先用 `--list`。不可变卷与加载器缓存变化时运行，11.5 收尾并入稳定覆盖。

- [mm/page-cache](mm/page-cache/README.md) · `node 'Source Code/tests/development/mm/page-cache/test.js' '<ShellBridge 构建目录>'`，6 项，先用 `--list`。仅文件页缓存基础或接口改动时启用，11.5 收尾合并到稳定 MM 专项并移除登记。

10.2 C 将 ext2 接口与启动覆盖并入正式测试：

- `tests/host/ext2-system/` 持有启动、Shell、故障、恢复和性能证据；命令与数量见 [模块指南](../TESTING.md)。
- `fstest.xqtb` 的 `file_io_probe.cpp` 持有真实输出 OOM、设备前缀和取消/退出清理检查；不再打包 ext2qa。
- 固定 test_fixture 与旧槽位隔离入口已退役，由真实 ext2 矩阵及清理检查覆盖。
- mmtest-hold、清理/回收门控和控制台私有替换夹具仍由各稳定专项持有，不默认加入回归。

没有活动的 ext2 临时开发入口。阶段证据保存在精确构建目录，不迁移旧报告身份。
