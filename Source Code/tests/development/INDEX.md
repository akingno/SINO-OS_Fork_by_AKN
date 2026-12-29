# 当前临时测试

- [终端 SDK](terminal/sdk/README.md) 仅 13.6–13.7 运行普通私有控制台 `test-console.js --sdk` 2 项，13.7 交接验收后整理。

10.2 C 将 ext2 接口与启动覆盖并入正式测试：

- `tests/host/ext2-system/` 持有启动、Shell、故障、恢复和性能证据；命令与数量见 [模块指南](../TESTING.md)。
- `fstest.xqtb` 的 `file_io_probe.cpp` 持有真实输出 OOM、设备前缀和取消/退出清理检查；不再打包 ext2qa。
- 固定 test_fixture 与旧槽位隔离入口已退役，由真实 ext2 矩阵及清理检查覆盖。
- mmtest-hold、清理/回收门控和控制台私有替换夹具仍由各稳定专项持有，不默认加入回归。

没有活动的 ext2 临时开发入口。阶段证据保存在精确构建目录，不迁移旧报告身份。
