# 14.12 A　来源清单与处理决定

> 本页记录阶段 A 的审计时点。卷标、测试数据与旧配置的最终取舍见[阶段 C](Stage-14.12-C.md)。

Pavonis OS 继续在[现有下游仓库](https://github.com/akingno/SINO-OS_Fork_by_AKN)开发。[上游](https://github.com/SkysoftStudio-Felix/SINO-OS)起点为 `bf0cad19002adf8f8f6d8be3efce1c044b05e252`，本次核对到 `2cb489d50daf21f08faaf8b966257efb2a516fbb`。开工分支 cpp，本地领先 origin/cpp 三个提交，只有未跟踪的 .claude/。origin 和 upstream 均与上述链接一致。来源和版权见[沿革](Licenses/Fork-Provenance.md)。

## 核对方法

`git merge-base --is-ancestor bf0cad1 2cb489d` 成功，`git rev-list --count bf0cad1..2cb489d` 为 255。两棵树分别有 201 和 689 个文件，49 个同路径，只有 NASM 的两份许可与两个程序原样保留。用 `git diff --name-status -M20% bf0cad1 2cb489d` 查跨版本移动，再用 `git log --follow` 和中间提交复查。例子是 `060a985` 到 `5b5c984` 之间的 console、disk、kernel、keyboard 和 lib/kstring，均由 .c 原样改名为 .cpp。

对两个提交的源码、汇编、头文件、链接脚本与构建脚本，在内存中比对去空白后的连续三行及连续 32 个词法片段（单词或单个非空白符号，包含注释）。据此定位搬移的函数、表和文字，再核对当前调用者。短小惯用写法、测试夹具和工具之间的相似片段只作线索。未命中不能证明独立重写。下文路径相对 [Source Code](../Source%20Code/README.md)，验证列供后续实际改动选用，A 只核对来源与引用。

## 实现与处置

| 范围及证据 | 当前调用者与具体约束 | 决定及验证入口 |
| --- | --- | --- |
| BIOS 和保护模式。上游 boot.asm、loader.asm、entry.asm、linker.ld 与当前 src32 同名文件沿革相连，保留了装载和入口汇编。当前 boot.asm 用 INT 13h 扩展读，loader.asm 核对交接标识 | BIOS → 引导扇区 → Loader → 内核。boot-layout.h 规定每扇区 512 字节、参数偏移 384、Loader 4096 字节、内核上限 389120 字节、系统卷起点 LBA 2048。启动代码预留 MBR 尾部 | 保留硬件约定。D 改文案后检查填充和镜像边界。14.13 双槽若扩容，同改 boot-layout.h、tools/boot-layout.js、装载器、镜像生成和校验。见[启动镜像](../Source%20Code/docs/boot-image.md) |
| 磁盘。disk.c → disk.cpp 仍见 ATA 寄存器操作。当前 shortWait、waitIrq、fs/block_device.h、vfs/volume.cpp 和 disk_hp.inc 承担等待、传输拆分与选卷 | ext2、系统卷与 /home。单次传输 65536 字节，非对齐读另计跨扇区，不能当作文件容量。HP 的第二分区 LBA 范围为 [2097152,4194304)，还核对控制器、序列号摘要、分区表及内容 | 保留。调传输量须联查 ATA 计数、跨界缓冲、超时和块层统计。14.13 另管迁移，核对[选卷](../Source%20Code/docs/volume-selection.md)、私盘 HP 测试 |
| PS/2 与控制台。keyboard.c 的扫描码表、kernel.c 的键盘环和 console.c 的光标操作延续至今。tools/test-keyboard.c 移至 tests/host/test-keyboard.cpp | IRQ → keyboard_decode → conhost → pvsh。kernel.cpp 用 128 项环及掩码 127，空一项区分满与空，可排队 127 项。console.cpp 当前按 VGA 文字帧显示 | 保留解码和光标操作。Stage 15 统一队列长度、索引回绕和满队列行为，分开核对模型 120×35、可见帧 80×25、历史 128 行与会话数。键盘宿主、终端模型和真实控制台验证 |
| RTC。提交 `59d0874` 把时钟移出 kernel，当前 rtc.cpp 的 snapshot、sample 和缓存已独立演化 | rtc_init、rtc_poll、rtc::hasWork 及 SYS_TIME。更新中轮询 1024 次，最多 4 轮比对，100 ticks 限制再次采样频率 | 保留有界失败与缓存。B 删除网络待办时保留 RTC 唤醒。变更采样时核对 ticks 频率、失败重试及 rtc-driver |
| 基础库。kernel.c 的 memcpy 等迁至 lib/kstring.cpp，kernel.h 的端口指令迁至 x86.h。types.h、user/runtime.cpp、user/sdk.h 仍有上游类型、字符串与运行库代码 | 启动、内核驱动及 ELF32 应用。32 位长度、端口宽度、C ABI 和内核/用户地址空间决定边界 | 保留有用的低层实现和两套链接边界。更改时核对内核链接、SDK 与普通启动。移除网络包装不连带删除通用运行库 |
| 进程与对象。process.c、object.c 和 api.h 可追到 task/process.cpp、object.cpp 及现有 ABI。保留了对象查找和部分系统调用结构 | 严格进程、管道、终端。object.h 为每进程 24 槽、全局 512 对象。identifiers.h 的 Cookies 要求 Count 小于 32，choose 接收 u32 位图 | Stage 15 联动改空位管理、代际编码、全局表和进程内存预算。同步核对作业与管道 8 项数组、组员和并发峰值。B 先保留对象编号，见[进程指南](Modules/task.md)及[系统调用指南](Modules/abi.md) |
| 回环网络。net.c、net.h、user/socket.h、netlib.c、nettest.c 的协议处理、包装和测试大量沿用 | net.cpp 的 NS 为 16，RX_CAP 为 1024，包数组 8 项。启动、自检、轮询、测试桥与等待探针仍调用。未发现 conhost、pvsh、gcmd 或 edit 依赖 | B 整体退役，核对下表。不要给测试专用回环栈扩容或在主线留一套注释实现 |
| 用户界面。上游 gui.c、graphics.c、install.c、settings.c、locale.inc、SysBASIC、旧应用与字体打包链已不在当前树。shell.c 片段仍见于 shell_bridge.cpp。当前 console_host.cpp、terminal_model.h、pvsh.cpp 与 editor/ 是后续用户态路径 | conhost 启动 PavoShell，后者调用 gcmd 和 edit。ShellBridge 供宿主验收。旧名称变更可见 `32c6804`，编辑器搬移可见 `59e6f7f` | 保留现有文字控制台和桥的非网络命令，不重复删除历史实现。Stage 15 改显示容量时核对编辑帧、补全、历史和屏幕 SDK |
| 镜像与宿主。build32.ps1、build-image32.js、release/launch.ps1、tools/host-tools.js、paths.js、qmp.js 有同名上游脚本和共同片段。vm-test.js 部分宿主逻辑可见于 dev-run.js 及控制台测试 | 普通、HP 远程、ShellBridge 共用构建链，发行脚本负责找 QEMU 与启动。历史测试中的通用 QMP 和镜像片段不能仅凭相似判作旧系统实现 | 保留工具。B 移除测试镜像中的网络程序，D 核对三种清单、压缩包和启动脚本。见[构建指南](Modules/boot.md) |

## B 的接口与迁移检查

1. **容量与范围**　网络数组限额仅存在于将退役的栈。保留通用事件、等待队列、时钟、对象和串口传输。B 开工时重新查调用者，新增实际应用依赖时先重新评估。
2. **前例**　Linux 1.0 的 kernel/sys.c 让 sys_break、sys_stty 返回 -ENOSYS，保留槽位会长期占号。Pavonis 已有 task/process.cpp 的 retiredCall，沿用本地 S_INVALID 及先于严格策略检查的顺序。当前无权网络调用返回 S_DENIED，测试要明确区分退役前后。
3. **兼容**　api.h 的 0x117–0x122 共 12 号保留，后继 SYS_MOVE 固定 0x123。CAP_NETWORK 是掩码 0x02，CAP_MANAGE 仍为 0x04。ObjType 的 SOCKET 占 3，PROCESS 仍为 4。14.13 单应用传输、Stage 15 扩容、Stage 16 服务与 IPC 均不可重用这些位置。
4. **迁移**　逐项核销 kernel.cpp 的 net_init、net_tests、net_poll 和 net::hasWork，task/scheduler.cpp 的轮询，task/process.cpp 的授权和分派，object.cpp 的关闭，shell_bridge.cpp 的 nettest。再移除 SDK 专属头、netlib、tools/user-programs.js 和 tools/build-xqtb.js 的专用输入，核对内核链接与计数。核对 tests/guest 的 policy_tests.cpp、probe.cpp、memory_wait_probe.h、nettest.cpp 及其宿主注册，保留非网络等待断言。
5. **真实使用者**　现有 nettest 和 wait-buffers-net 是测试入口。HP 串口开发和 14.13 更新继续通过串口链路。B 验证退役返回、授权、对象清理、空闲唤醒、键盘和串口响应，移除旧测试后再核对选测清单。

## C 与 D 的命名边界

| 命中 | 处理 |
| --- | --- |
| 新产品标识 | 四字母位置用 `PAVO`，普通产品名用 `Pavonis` 或 `Pavonis OS`，全大写长名称沿用 `PAVONIS`。当前树没有精确大小写的 `Sino` 文本命中。新数据卷已用 PAVO，启动签名已用 PAVOHD01。ext2 卷标字段本身有 16 字节，四字母是命名选择。 |
| 已部署介质和归档 | 保留 fs/ext2/volume_label.h、release/check-data.ps1 和 tools/hardware/system-plan.js 的旧 SINO 数据卷识别，系统卷 PAVO-SYSTEM 继续排除。disk_hp.inc 中 SINO-RAW- 加 UUID 是一次性准备标记，需精确核对整扇区和哨兵。tools/boot-image.js 的 SINOHD01 和旧文件名只供旧归档分支。不得批量改盘或放宽校验。 |
| 兼容输入与测试 | hardware.ps1、tools/hardware/capture.js 和 link.js 保留旧会话、日志与紧急标记读取。build32.ps1 和 tools/dev-run.js 的 SINO_EXT2_* 是旧环境变量回退，release/launch.ps1 的 sino\QEMU 是兼容搜索路径。C 核对使用者后统一取舍。旧 .gitignore 规则防止提交历史输出。SINOSEG1、user.sino、夹具正文、旧 XQTB 反例和 HP 模拟数据保持可复现，sino.test 随 B 的网络测试删除。 |
| 版本与发布 | D 统一 src32/loader.asm、kernel.cpp、user/shell_banner.h、build-image32.js、disk32 的 ABOUT、KERNEL、README、SOURCES 和 release 的 Getting Started、Release Notes 中的当前 0.10。PavoShell 和 pavofetch 共用品牌头。源码 README 的上游链接文字误写 Pavonis OS 0.10，应恢复历史名称 SINO 0.10 / SysBASIC 0.3.0。版本字符串与 ABI、协议及磁盘格式分开。 |
| 来源、许可证和历史 | 保留 SINO-OS 仓库名与链接、SINO contributors、AKN、MIT 正文和 /boot/license.txt，保留 NASM 3.02 的 BSD-2-Clause 声明。旧字体、拼音、图形资源已不在当前打包树，历史文档中的 SINODSK1 和具体旧文件名不改。根 README 只简述下游关系，贡献和许可说明归入来源文档。 |

本阶段未发现需要仅因上游来源改写的汇编。C 先复核兼容输入与剩余实际限制，涉及介质变更应先独立制定恢复方案。A 未运行系统回归、构建或真机操作，未改变发行版、远端或磁盘内容。
