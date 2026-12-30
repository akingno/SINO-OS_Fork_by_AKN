# 引导、构建与发行

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

构建入口见 [开发说明](../Development.md)。从镜像布局追到 Loader 交接和 kmain。构建产物位于仓库根的 Build Output/，不提交。

15.7 的 Loader 在磁盘装载后选择 VBE 或 VGA。按住 Shift 强制 VGA。boot-layout.h 定义 0x5300 独立显示记录，保留原系统卷交接。先核对 4096 字节装配上限和 BIOS 字体缓冲。普通 test-boot.js 1 项验证像素启动，--disk 8 和 RAM 构建 --ram 8 按选测指南触发。详见[显示交接](../../Source%20Code/docs/framebuffer.md)。

## 阅读入口

相关文档按需查阅。[boot-image](../../Source%20Code/docs/boot-image.md)、[architecture](../../Source%20Code/docs/architecture.md)、[testing](../../Source%20Code/docs/testing.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`build32.ps1`](../../Source%20Code/build32.ps1)
- [`build-image32.js`](../../Source%20Code/build-image32.js)
- [`src32/boot.asm`](../../Source%20Code/src32/boot.asm)
- [`src32/loader.asm`](../../Source%20Code/src32/loader.asm)
- [`src32/kernel.cpp`](../../Source%20Code/src32/kernel.cpp)
- [`src32/boot-layout.h`](../../Source%20Code/src32/boot-layout.h)
- [`tools/boot-image.js`](../../Source%20Code/tools/boot-image.js)
- [`release/launch.ps1`](../../Source%20Code/release/launch.ps1)

## 产品版本与发行

- [product-version.h](../../Source%20Code/src32/product-version.h) 定义产品版本。Stage X 使用 0.X，子阶段 X.Y 使用 0.X.Y。内核和用户程序直接引用，构建脚本通过 tools/product-version.js 将同一值传入 NASM 和镜像清单。Build ID、ABI、磁盘与串口协议各自独立。
- 调整版本时一并更新 disk32 下四份 TXT 和 release 下入门说明、发行说明的标题。build-image32.js 对所有镜像变体校验标题。普通发行目录随启动器提供 Getting Started.txt、Release Notes.md 和 LICENSE。镜像内许可在 /boot/license.txt。
- 版本显示选测见[测试指南](../../Source%20Code/tests/TESTING.md)。改动打包内容另选下方发行启动器 2 项。

## 何时查看其他模块

内存地图和页表转 [内存管理](mm.md)。系统卷识别转 [ext2 文件系统](ext2.md)。用户程序构建转 [用户 SDK 与应用构建](sdk.md)。HP 实物操作转 [HP 真机操作](hp.md)。

## 开发约束与补充说明

构建和打包规则见[输出目录](../Development.md#build-output)。根入口按构建编号写入 dev/runs。直接调用 build-release.ps1 且未指定目录时生成独立 package 轮次。正式发行物按版本另存 release。归档使用 tools/archive-build.js，部署前核对 ID 与校验值。目录和符号验证见[选测指南](../../Source%20Code/tests/TESTING.md)的 test-output.js 6 项。

发行启动文件在 `Source Code/release/`：将 `PAVONIS.img`、`Start PAVONIS.cmd`、`launch.ps1`、`check-data.ps1`、`new-data.ps1` 放在同一目录，从 启动镜像 启动，个人文件写入 `Data/data-ext2.img`。

32 位 x86 BIOS，单体内核，纯文字控制台。退役 GUI 调用、旧线程调用和 SYS_LEASE 保留编号，两种策略下均返回 `S_INVALID`。普通镜像通过 VGA 80×25 文字控制台自动进入 Ring 3 pvsh；pvsh 直接创建 gcmd 或从可执行挂载点启动程序（显式路径或 PATH 查找，默认 /boot:/apps），conhost 只启动并监督根 Shell。ShellBridge 镜像提供独立测试通道，并打包无界面 Shell / 会话探针 brokerqa。普通镜像自动启动 conhost.xqtb 和 pvsh.xqtb，日志依次确认 `PAVONIS CLI ready` 与 `CONSOLE SHELL ready`；US 键盘直接输入，文字屏幕仅显示 ASCII，UTF-8 文件数据保留。主循环依次推进串口日志、RTC、ShellBridge（启用时）、用户线程。SYS_CONSOLE=0x150 仅授予内核启动的 conhost；普通或严格启动的相同程序也不能取得设备权限。

PAVONIS.img 是 BIOS/MBR 硬盘镜像，系统分区从 1 MiB 开始。开发、发行和验收默认 4096 MiB RAM、1 个虚拟 CPU；启动阶段的 64 MiB 临时映射保留。测试报告用 QMP 核对实际内存与 CPU；32 位非 PAE 仅管理 E820 在 4 GiB 以下的可用页，不保证安装 RAM 全部可用。

- 启动布局见 `src32/boot-layout.h`。MBR 后为 4 KiB loader 和最多 380 KiB 内核。BIOS EDD 通过 0x70000 缓冲区分批加载，IDE 唯一匹配时由内核按需读取只读系统卷，其余情况在 E820 可用直映区高端预载实际 ext2 内容。页池从 4 MiB 开始。普通构建的 `test-boot.js --disk` 和 `--demand` 各 8 项，先加 --list。

发行启动器专项：`node "Source Code/tests/host/test-release.js" <本轮普通 BuildOnly 目录>`，2 项，先 `--list`。直接运行发行 launch.ps1 的无窗口测试模式，覆盖新目录实际盘映射、中文路径非清洁盘修复及可写屏幕；使用私有目录和独立 QMP 端口。该入口必须运行真实启动器，不能由 specialty.js 的 ShellBridge VM 启动替代。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 构建、引导 | build32.ps1、build-image32.js、src32/loader.asm、src32/kernel.cpp:kmain | `tests/host/test-boot.js <普通 BuildOnly 目录>`；1 项 |
