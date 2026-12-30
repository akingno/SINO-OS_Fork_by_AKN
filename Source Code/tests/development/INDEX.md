# 当前临时测试

15.7 的只探测 Loader 与错误映射注入已收尾。私有副本在 Build Output/temp/vbe-probe-JXNa7g，未接入正式镜像。永久边界检查归入 model.terminal，普通 VBE 启动归入 boot.ordinary。

13.7 已将终端 SDK 探针提升为 tests/guest/screen_qa.cpp，稳定控制台 --sdk 目前 7 项。Stage 13 的编辑器和配色检查均已进入稳定专项，当前无活动的 Stage 13 临时测试。

10.2 C 将 ext2 接口与启动覆盖并入正式测试：

- `tests/host/ext2-system/` 持有启动、Shell、故障、恢复和性能证据；命令与数量见 [模块指南](../TESTING.md)。
- `fstest.xqtb` 的 `file_io_probe.cpp` 持有真实输出 OOM、设备前缀和取消/退出清理检查；不再打包 ext2qa。
- 固定 test_fixture 与旧槽位隔离入口已退役，由真实 ext2 矩阵及清理检查覆盖。
- mmtest-hold、清理/回收门控和控制台私有替换夹具仍由各稳定专项持有，不默认加入回归。

没有活动的 ext2 临时开发入口。阶段证据保存在精确构建目录，不迁移旧报告身份。
