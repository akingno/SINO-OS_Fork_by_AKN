# HP 真机操作

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

日常开发保留已安装的远程开发版。换装普通版属于独立发行验收，只有明确安排发行测试时才考虑。先核对现场、构建和卷身份，按 [串口手册](../Serial-Remote.md) 从只读命令开始。

刷机前执行[介质核验与迁移清单](../Stage-14.12-C.md)。裸写图案测试只开放给非远程调试构建的 PIIX 私盘，真实 HP 禁用。

## 阅读入口

部署前按[硬件构建归档](../Development.md#preserve-a-hardware-build)保存并验证精确版本。串口记录存 hardware，镜像和符号存 archive。旧 runs 不可用时，用 verify 返回的归档目录采集或回放。归档失败保留原轮次，不能拿其他版本代替。

相关文档按需查阅。[boot-image](../../Source%20Code/docs/boot-image.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`../serial.ps1`](../../serial.ps1)
- [`../hardware.ps1`](../../hardware.ps1)
- [`tools/hardware/collector.js`](../../Source%20Code/tools/hardware/collector.js)
- [`tools/hardware/link.js`](../../Source%20Code/tools/hardware/link.js)
- [`tools/hardware/relay.ps1`](../../Source%20Code/tools/hardware/relay.ps1)
- [`tools/hardware/system-plan.js`](../../Source%20Code/tools/hardware/system-plan.js)
- [`src32/disk_hp.inc`](../../Source%20Code/src32/disk_hp.inc)

## 何时查看其他模块

安装边界见 [SSD 安装记录](../HP-SSD-Install.md)。引导转 [引导、构建与发行](boot.md)，卷选择转 [块设备、磁盘与选卷](storage.md)，故障解析转 [日志与故障回溯](logs.md)。

## 操作与验收记录

真机适配先读 [HP Compaq 6730b 硬件与 BIOS 基线](../HP-Compaq-6730b.md)，含实测串口、启动介质、内存地图和仍待验证的硬件条件。

从 Windows 协助操作真机上的 Pavonis OS 时，先读 [真机操作与交接指南](../Serial-Remote.md)，按现场状态接入串口、运行命令、传输文件并安全停机。

[14.9 HP 验收与构建证据](../HP-Acceptance.md)区分 SSD 开发版、普通版和只读救援盘。使用 [Windows 串口操作手册](../Serial-Remote.md)核对实际 Build ID；SSD 已安装，无需重复部署。

Stage 14 的实施顺序、日志开关、真机验收和交接见 [真机启动与双机调试计划](../Stage-14.md)。

更新 SSD 前按[离线准备说明](../HP-SSD-Install.md#下次更新前的离线准备)核验备份。远程命令可用 `hardware.ps1 -Preview` 离线核对引号。

## 串口应用安装

16.1d 的远程开发版使用 [本机确认流程](../Serial-Remote.md#应用安装)。Windows 入口为 hardware.ps1 和 tools/hardware/deploy.js，受信控制台在 user/platform/services/conhost/install.inc 接收，src32/filesys.cpp 固定暂存对象并交给 vfs/installed.cpp。vfs/catalog.inc 管理带认证的 P2 版本记录。换远程镜像前保护原构建和制品，密钥不同不会自动承认旧记录。回归选 test-boot.js --remote，见选测指南。15.9 不支持安装。

## 验证

按选测指南区分 HP、Remote 和 RamOnly 构建。QEMU 结果与实机结果分开记录。涉及插拔、开关机或刷盘时，逐步说明设备、动作、预期和反馈，等机主确认后继续。
