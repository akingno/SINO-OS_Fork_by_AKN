# 块设备、磁盘与选卷

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先分辨设备、分区和卷的相对偏移。核对逻辑扇区、读写范围、超时和失败后已完成的字节数。

HP 的 P2 检查失败时保持写入关闭。检查 [磁盘预检](../../Source%20Code/src32/disk_hp.inc) 和 [启动状态映射](../../Source%20Code/src32/fs/ext2/startup.cpp)，恢复操作见[手册](../Serial-Remote.md#hp-数据卷异常时如何处理)。

## 阅读入口

相关文档按需查阅。[block-device](../../Source%20Code/docs/block-device.md)、[volume-selection](../../Source%20Code/docs/volume-selection.md)、[volume-isolation](../../Source%20Code/docs/volume-isolation.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/fs/block_device.h`](../../Source%20Code/src32/fs/block_device.h)
- [`src32/fs/block_device.cpp`](../../Source%20Code/src32/fs/block_device.cpp)
- [`src32/vfs/volume.cpp`](../../Source%20Code/src32/vfs/volume.cpp)
- [`src32/disk.cpp`](../../Source%20Code/src32/disk.cpp)
- [`src32/disk_hp.inc`](../../Source%20Code/src32/disk_hp.inc)
- [`tools/vm-volumes.js`](../../Source%20Code/tools/vm-volumes.js)

## 何时查看其他模块

修改 ext2 格式转 [ext2 文件系统](ext2.md)。修改 BIOS 交接转 [引导、构建与发行](boot.md)。真实设备操作先读 [HP 真机操作](hp.md)。

## 开发约束与补充说明

- 独立块设备卷视图按 u64 检查设备、卷及字节范围，ATA 按请求选择 LBA28 或 LBA48，硬盘要求 512 字节逻辑扇区，单次65536字节；读可不对齐，非对齐写入拒绝。只读不进入写/flush，部分错误保留已确认字节数，不自动重试或刷新。单扇区 PIO 按 READ/WRITE/FLUSH 阶段等待 IRQ，通道 Mutex 串行化；最多129次读或128次写，绝对期限与复位/停用见 docs/block-device.md。块 I/O 可睡眠，只允许 IF=1 的线程上下文。

- 数据卷只认完整补零的 `PAVO`。内核、宿主修复和 HP 部署同步核对，旧卷离线处理，见[迁移清单](../Stage-14.12-C.md)。
- vfs/volume 从运行时设备/MBR 主分区或显式裸卷发现边界，坏表不回退，GPT/扩展布局不支持。系统 ext2 只读根，数据卷挂 /home；数据失败回退只读工作区并显示原因。开发/发行用独立 data-ext2.img，已有 data.img 原样保留；不自动格式化未知盘。首次创建默认 1 GiB 稀疏盘（4 KiB 块，PAVONIS_DATA_MIB 可指定），测试模板仍为 16 MiB。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 有界块设备与卷视图 | src32/fs/block_device.h/cpp、disk_limits.h；契约 docs/block-device.md | `node 'Source Code/tests/host/test-vfs.js' block`，6 项，大盘另选 ext2-system/large-disk.js 4 项，先加 --list；新增单元做 BuildOnly；实际初始化/旧卷筛选/提交变化才按 TESTING 追加启动/persistence；不代表真实ext2或实体PIO时序验收 |
| 运行时卷发现与身份选择 | src32/vfs/volume.h/cpp、fs/ext2/startup.cpp、tools/vm-volumes.js；契约 docs/volume-selection.md | 同一稳定VFS入口 `selection` 4项，先加 --list；旧来源/适配变化加persistence4，VM映射/身份变化加vm-config4；新卷不自动初始化，脚本probe不代表真实ext2格式校验 |
