# 当前临时测试

仅登记仍有实际调用的开发设施。规则见 [README.md](README.md)，稳定测试选择见 [模块指南](../TESTING.md)。

| 过渡设施 | 调用入口与启用条件 | 删除条件 |
| --- | --- | --- |
| ext2 B Ring 3 只读接口 | `node 'Source Code/tests/development/ext2/ring3.js' <ext2-4096/ext2-1024/ext2-2048/rev0> <ShellBridge目录>`，分别8/2/2/1项，先以 --list 替换目录；仅接口/委派/测试通道改动时运行 | 10.2 C 切换后由正式命令承接，删除 ext2qa、SCS2 op8 与根目录工作线程 |
| ext2 A 开机挂载 | `node 'Source Code/tests/development/ext2/vm.js' <mount/slot3/bad/unsupported/rollback/ambiguous/uuid> <ShellBridge目录>`，每组 1 项；uuid 使用设置 SINO_EXT2_UUID 的独立构建，以 `--list` 替换目录预览；普通启动加 `test-boot.js <普通目录> --ext2 <夹具.img.gz>`，1 项 | 10.2 C 由正式启动/失败诊断覆盖后删除；普通启动的只读卷哈希检查继续保留 |
| ext2 C 内存与退出 | `node 'Source Code/tests/development/ext2/faults.js' <memory/cleanup> <ShellBridge目录>`，各 2 项，以 --list 替换目录 | 10.2 C 迁移覆盖后删除 ext2qa 具名注入白名单和只读线程布局符号 |
| ext2 C 设备错误 | `node 'Source Code/tests/development/ext2/io.js' <ShellBridge目录>`，2 项；先 --list，blkdebug 仅私有卷副本 | 10.2 C 由正式文件调用者承接前缀/错误断言后删除；共享 blkdebug 卷工具保留 |
| src32/vfs/test_fixture.*、vfs-fixture-images.js、probe的/vfs-live | 稳定test-volume-isolation.js，4项；仅ShellBridge且IDE1/3存在完整固定保护卷标记时启用，普通镜像不编入 | 正式后端接管相同隔离/寿命断言时迁移覆盖；10.2切换必须删除固定头、脚本、模式及fixture-only符号，不保留无调用者探针 |

卷视图、完整镜像哈希和共享预算释放的检查继续由稳定入口承担，具体命令和证据格式见 [卷隔离契约](../../docs/volume-isolation.md)。

以下设施已由稳定专项持有，不登记为自动运行的临时业务用例：
- `mmtest-hold kind phase`：仅ShellBridge、仅reclaim.snx或probe.snx完整PID，kind=1范围/2丢弃、phase=1准备/2提交/3元数据；0 0撤销，1000tick自动失效，退出绕过。ranges/cleanup/kernel-sleep/task-liveness负责启用与finally或退出撤销。将来统一事务测试屏障取代时一并删除入口。
- conaudit/outaudit/shlaudit及schedload仅构建为带hash的私有ISO替换夹具，不打包正式盘；稳定console的--audit/--oom/--oom-large-shell与scheduling-console拥有覆盖，未来正式故障注入机制替代时删除对应夹具及快照项。
- `test-memory-performance.js`2项及--cleanup2已提升稳定独立覆盖；不加入默认业务回归。每次按模块指南选择。

只读 ext2 宿主覆盖已提升为 `tests/host/test-ext2.js` read 16 / reject 9；生成脚本、Linux 镜像和证据由 `tests/fixtures/ext2/` 长期持有。

可写 ext2 的状态基础、文件/目录/属性/回收和 Linux 往返已合并提升为 `tests/host/test-ext2.js` write 20 / write-faults 8 / write-order 14；临时 ext2-write 目录与活动登记已清理，不加入默认回归。

镜像生成与只读内存设备已提升为稳定 `test-ext2.js image`，8 项，见 host/ext2/image/README.md；无临时活动登记。
