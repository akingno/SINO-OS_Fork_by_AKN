# 10.2 B 复查修正（2026-12-25）

本轮仅修 B，不开始 C。上一轮完成记录漏掉宿主非清洁盘检查接入，且若干调用者边界没有覆盖，原“B 已全部核销”结论不准确；本记录补充具体修正与各自构建证据，不重标旧报告。

1. cat 保留 64 KiB 文件读取缓冲，但终端输出按最多 4096 字节拆分并逐段处理错误；4096、4097、70000 字节均核对完整输出。
2. 宿主检查由 release/check-data.ps1 统一实现，tools/check-data.js 供开发与私有恢复使用，release/launch.ps1 直接调用同一 PowerShell 脚本。清洁盘不依赖 WSL；非清洁盘在 VM 停止后用 Debian /usr/sbin/e2fsck 检查精确裸卷或 MBR 分区。记录 -fn 前态、-p 退出码及 -fn 后态，后态同时拒绝 `? no`；只接受 -p 为 0/1 且重新读出的清洁状态正确。缺工具、占用、坏布局或未修复错误阻止启动，绝不自动 -y。PAVONIS_WSL_DISTRO 可显式指定发行版。候选开发使用独立 data-ext2.img，默认仍用原 data.img，未执行 C。
3. 默认 process 探针读取 SNX 夹具的容量恢复 MAX_FILE；额外一个字节的数组仍保留给候选超 64 KiB 边界测试。
4. 文件命令识别使用独立内部正值 NotAFileCommand，内核 S_NOTSUPPORTED 作为真实文件错误打印。
5. ls -l 对单项 stat/open 失败显示该名称及错误码，继续列举；Unknown 类型遇到 IsDirectory 后按目录打开。目录名恢复 `/`；控制字节用 display_name 转义。
6. 控制台审计/OOM/调度夹具从同次构建清单重建私有 ext2 系统卷，核对替换程序哈希；默认 FAT12 分支保留。调度负载由测试替换的 gcmd 接收 echo load，不恢复已退役的生产 spin 命令。
7. 新增首次 user 创建后立即检查盘上清洁状态、boot 写授权拒绝、规范行 1024 字节边界、真实 Shell 提交失败、cp 源版本变化、启动通道加载源变化等断言。
8. auto-fail 测试角色按建议在输出完成后 Yield(100)，避免控制端尚未观察结果时会话已经消失；不修改生产会话时序。
9. 删除旧补全分支内永远无法编译的候选代码。
10. conhost 对输入 S_NOMEM 记录拒绝原因并丢弃本次输入，保留会话；测试私有 conaudit 注入同样的失败。特权 ConsoleOp::WorkspaceStatus=3 只读查询当前数据挂载状态（参数必须为零），沿原 console 授权；控制台显示损坏/非清洁、缺盘、格式或 I/O 原因，并说明只读回退不代表文件已擦除。

## 分步验收

路径相对 Build Output/dev/runs，各报告属于各自源码身份。

| 范围 | 精确报告 | 结果 |
| --- | --- | --- |
| user 创建后的持久化、回退/只读/回滚 | ext2-startup-Muphos/report.json | 4/4 |
| 控制台输入 OOM、1024 行、监督、输出、取消 | dev-20261225-125120-6f736f7e/console-BL7ETR/console-report.json | 5/5 |
| 命令 OOM | dev-20261225-125120-6f736f7e/console-YQFCN4/console-report.json | 1/1 |
| 大 Shell OOM | dev-20261225-125120-6f736f7e/console-hvUnaL/console-report.json | 1/1 |
| 完整 cat、ls/特殊类型/转义/boot、cp/加载源变化 | regression-20261225-130025-35e3f0d0/ext2-b-review-report.json | 6/6 |
| Shell 提交失败提示 | regression-20261225-125823-41b75ce0/ext2-b-commit-failure-report.json | 1/1 |
| 清洁无工具、裸卷/分区修复、缺工具、坏布局、占用、真实返回 4 | ext2-host-check-0QVLRT/report.json | 7/7 |
| 调度控制台私有 ext2 夹具 | dev-20261225-130334-b69153ff/scheduler-console-OI4Te6/scheduler-console-report.json | 1/1 |
| 非清洁盘回退原因的实际 VGA 显示 | dev-20261225-130334-b69153ff/console-6h4FnR/console-report.json | 1/1 |
| 写入中断、精确原盘检查、冷启动完整保留内容 | regression-20261225-130509-d73f084f/ext2-recovery-report.json | 2/2 |
| 候选 interactive | regression-20261225-130509-d73f084f/regression-report.json | 1/1 |
| 默认 process（含冷启动）/interactive/policy | regression-20261225-130655-67c0dd5f/regression-report.json | 11/11 |
| 默认普通启动 | dev-20261225-130808-eeb3e9b1/boot-BCIuic/boot-report.json | 1/1 |
| 固定 1023/1024 行与参数边界、编辑帧和终端模型 | ext2-editor-20wJG5/report.json | 3/3 |

测试开发期间发现并修正输出收集器未排空终端、错误使用单进程退出计数辅助函数、boot 授权负例预期、PowerShell stdin 末尾 CRLF 和 loop detach 的异步卸载等问题；失败记录保留，不记作通过。实际返回 4 时工具最后一行不带换行，退出码标记已独立换行，保留原始 checker 和 runner 两个退出码。失败卸载遗留的本轮临时挂载已清理。

本轮修正全部完成。各步最终通过合计 45 项（不同构建配置分别计数），没有运行全量回归；未重复旧 1280 MiB 基线。实际中断盘前态 state=0，e2fsck -p 返回 1，后态 state=1，冷启动正常挂载且已提交文件完整保留。人工处理用例为真实重复数据块，返回 4，未执行 -y。

最终默认普通内核 220736 字节、最大栈 5548/6144；候选内核 258528/223840 字节，最大栈 6104/5540。最后一项编辑宿主测试仅加强测试断言，未重新把此前 VM 报告标为该测试源码快照。每个报告保留构建/源码身份。C、默认文件系统切换和旧代码删除均未开始。

临时覆盖继续按 INDEX 登记到 C 合并后收尾；稳定业务 ID 数量不变。新的发行辅助脚本 check-data.ps1 必须与 launch.ps1 一起复制，文档已同步。
