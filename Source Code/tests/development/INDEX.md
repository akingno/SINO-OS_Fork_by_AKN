# 当前临时测试

仅登记仍有实际调用的开发设施。规则见 [README.md](README.md)，稳定测试选择见 [模块指南](../TESTING.md)。当前无独立临时测试入口。

| 过渡设施 | 调用入口与启用条件 | 删除条件 |
| --- | --- | --- |
| src32/vfs/test_fixture.*、vfs-fixture-images.js、probe的/vfs-live | 稳定test-volume-isolation.js，4项；仅ShellBridge且IDE1/3存在完整固定保护卷标记时启用，普通镜像不编入 | 正式后端接管相同隔离/寿命断言时迁移覆盖；10.2切换必须删除固定头、脚本、模式及fixture-only符号，不保留无调用者探针 |

卷视图、完整镜像哈希和共享预算释放的检查继续由稳定入口承担，具体命令和证据格式见 [卷隔离契约](../../docs/volume-isolation.md)。
