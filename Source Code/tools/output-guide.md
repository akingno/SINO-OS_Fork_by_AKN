# Build Output 清理说明

日常只筛选以下两处。请按完整目录名处理，工具不会按日期或“删”前缀自动清理。

| 目录 | 可以清理的条件 |
| --- | --- |
| dev/runs/ | 构建、测试、QEMU 和串口采集都已结束，报告不再需要，已部署版本已独立归档并验证 |
| temp/ | 临时任务已结束，需要的结论和证据已移出 |

先核对运行命令输出的目录和 dev/current-run.json 中的 buildId、runDirectory、pid。记录可能过期，也不覆盖所有测试。核对实际进程和正在使用的镜像，不能判定时保留。不要删除整个 dev。

保留 dev/data-ext2.img、dev/backups/、dev/build.lock、dev/current-run.json、hardware/（真机记录）、archive/（可追溯构建）、release/（发行物）。旧散件及本地补丁、工具和备份请逐项确认。

从仓库根运行 `node "Source Code/tools/output.js" temp audit` 取得独立临时目录。勿把整个仓库复制到自身输出目录。
运行 `node "Source Code/tools/archive-build.js" verify <build-id>` 核验归档。没有成功归档的真机构建必须保留原目录。
本说明由 Source Code/tools/output-guide.md 在缺失时生成。完整约定见 Documentation/Development.md。
