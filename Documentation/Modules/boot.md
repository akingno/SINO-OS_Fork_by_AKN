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

## 内核编译与栈检查

Remote 构建使用 Windows 随机源生成 32 字节的构建专用密钥，写入内核构建输入。保护远程镜像和全部构建目录，旧目录只由对应镜像自动恢复。Remote 构建在本轮目录的 sdk/ 保存同批头文件、静态运行库对象、构建参数和版本。dev-run.js 核对 SDK 指纹，archive-build.js 逐文件验证。test-output.js 支持使用该远程版检查离线归档。

仓库根目录执行 dev.ps1 -BuildOnly 或 regression.ps1 -BuildOnly。dev.ps1 的串口、RAM、只读探测及 HP 配置和 build32.ps1 的 SELFTEST 使用同一条内核编译路径。内核和用户态共用 WSL Debian 的 clang++。内核目标 i386-w64-windows-gnu，用户态目标 i386-unknown-none-elf。Windows 需要 Node.js、tar、随仓库提供的 NASM 和 LLVM-MinGW x86_64 UCRT。PAVONIS_LLVM 指向 bin 目录，默认位置见[开发说明](../Development.md)。Debian 需要 clang、lld、llvm-19、nasm、bash、tar、sha256sum 和libc++-19-dev, libc++abi-19-dev, libclang-rt-19-dev, libunwind-19-dev。

build32.ps1 按调用新建本轮目录下的 kernel-<随机编号>/。tools/kernel-clang.js 和 kernel-clang.sh 每个变体批量编译一次。先检查栈，再链接和提取平坦内核。入口、装载余量、BSS 和浮点指令检查通过后才交给镜像生成器。查看 inputs-*.json、host-versions.txt、kernel-*/version.txt、flags.txt、manifest.json 和 kernel-*.stack.json、.layout.json、.map、.nm、.asm。调试串口镜像时用本轮 kernel-normal.exe 和 llvm-addr2line 解析地址。

tools/clang-stack-graph.js 核对清单、哈希和 .su，将 COFF 对象、节、偏移相同的函数别名合并。沿反汇编控制流计算活跃栈用量，普通调用另计返回地址，尾跳要求已恢复栈。内嵌跳转表的数据须逐项核对链接地址才可排除出浮点检查。kernel-*.stack.json 列出线程入口、VFS、IRQ 和变体根的最深路径、剩余字节和中断叠加。单帧上限 1024 字节，路径上限 6144 字节。回调族、汇编边界、递归上界与线程入口由 check-clang-stack.js 显式维护，新增调用者时同步核对。ShellBridge 单独验证破坏性探针保留 512 字节递归帧。选测见[测试指南](../../Source%20Code/tests/TESTING.md)。

内核由 tools/kernel-link.js 调用 ld.lld -flavor link。entry.o 排在最前，src32/boundaries.asm 提供代码末端和 BSS 两端。LLD 将 BSS 合入 .data，首次链接测出未初始化区起点，第二次仅在虚拟地址空间预留至 0x100000。tools/kernel-pe.js 从 PE32 节表按装载地址提取文件内容，忽略调试节。镜像生成核对 layout.json 中的变体、地址范围、PE 与平坦文件 SHA256。map 仅供诊断。
