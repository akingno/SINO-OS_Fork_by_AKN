# PAVONIS 开发对话入口

适用范围：本仓库。先确定任务所属区域，读下表列出的入口与对应测试；接口或证据不足时再沿调用链扩大范围。无需先扫描全仓。

## Linux 1.0 离线参考

需要参考 Linux 1.0 时，优先读本地 [中文索引](akn_learning/reference/Linux1.0/README.md)，再查 `akn_learning/reference/Linux1.0/linux/` 下的原版源码与随包文档。该目录被 Git 忽略，搜索示例为 `rg --no-ignore -n 'do_execve' 'akn_learning/reference/Linux1.0/linux'`。缺少解压目录时先查同级 `archive/` 的原包。仅在本地资料缺失、无法解答或用户明确要求联网时再上网查找，避免重复下载。

## 仓库结构

| 目录 | 说明 |
| --- | --- |
| `Source Code/` | 唯一开发源码目录 |
| `Source Code/src32/` | 内核（C++17 + x86 汇编） |
| `Source Code/src32/task/` | 进程、线程、调度；task.h 为跨模块接口，internal.h 不向其他子系统暴露 |
| `Source Code/src32/sync/` | 单核短临界区与同步边界；IrqGuard 保存/恢复原 IF |
| `Source Code/src32/mm/` | 独立内存管理子系统（page.cpp、slab.cpp、kmalloc.cpp、paging.cpp、kmap.cpp、vma.cpp、address_space.cpp、range.cpp、uaccess.cpp） |
| `Source Code/src32/vfs/` | 新 VFS 引用/挂载/路径/范围/发布、授权、请求执行器、打开内容与文件/目录 v2（vfs.h、backend.h、authority.h、request.h、open_file.h、directory.h、abi.h；契约 docs/vfs-core.md）；唯一生产后端为 ext2 |
| `Source Code/user/` | Ring 3 CLI 程序（pvsh、gcmd、conhost 等） |
| `Source Code/tools/` | 构建、发布与共享开发工具 |
| `Source Code/tests/` | 稳定套件、Ring 3 探针、共享工具；TESTING.md 为 AI 选测入口 |
| `Source Code/tests/development/` | 当前功能的临时测试；显式登记和收尾，不自动回归 |
| `Source Code/docs/` | 技术契约文档，README.md 为分类索引 |
| `Source Code/disk32/` | 启动盘内容与字体资源 |
| `Documentation/` | 项目文档、许可与截图 |
| `Build Output/` | 构建产物（不提交） |
| `akn_learning/` | 本地个人教材，干净 clone 中没有它 |

## 当前测试约定

日常验收范围：启动、严格进程、文件与持久化、流与会话、Shell。文字控制台专项允许仅针对其 PS/2 输入发送 QMP 按键并读取 VGA 文字内存。键盘扫描码、终端和编辑器的宿主逻辑测试保留。

每个开发步骤只自动运行与改动直接相关的命令和接口测试，合计最多 50 项（含选跑的旧用例）。每个专项的自动验收可执行最多 20 个相关用例。运行前确认用例数，成功只通过摘要脚本查看结果，失败才查看对应日志片段。统一回归用 `test-summary.ps1 -RunDirectory <本轮目录>`，独立专项用 `test-summary.ps1 -ReportFile <本次精确JSON路径>`；不自动猜测报告或把旧摘要当作当前验收。

**AI 选测必须先读 [模块 → 测试命令指南](Source Code/tests/TESTING.md)，只匹配本次模块及追加条件。** 不逐个查阅所有测试，不因修改 task/process.cpp 等共享文件就全跑关联模块。完整目录仅在指南没有对应项、需要明确追加或用户要求列举时查阅。

- 运行前说明模块、命令、选择原因和用例数；统一入口用同一选择加 `-List` 预览。重复/重叠选择自动去重；漏跑、重跑或额外 ID 不能通过。
- 通过后停止。仅因新的修改、失败或明确的未验证影响扩大或重跑；50/20 是上限，不是目标。测试器检查仅在测试框架变化时运行，纯文档/目录说明修改不启动系统回归。
- `-Full` 仅供用户显式全量验收，AI 不以此绕过本步限制。压力和全量 core 不自动追加。同一轮共用构建与摘要；源码/测试身份变化后遵守重建检查，不强行复用旧镜像。

稳定业务用例在 tests/host/suites/，不互相调用；固定 ID 在 tests/support/regression-cases.json，组合仅放在 regression-suites.js / regression-catalog.js。新增独立专项用 tests/support/specialty.js 启动，不复制启动代码。统一入口保留 24 个功能组 / 95 个固定 ID（core 23 组 / 86 项，stress 1 组 / 9 项）。新增或修改入口时同步更新模块指南；全部数量和其他专项见 [当前测试目录](Source Code/docs/test-catalog.md)。

常用测试选择（仓库根目录，PowerShell）：

```powershell
.\regression.ps1 -Suite persistence   # 独立持久化检查，4 项
.\regression.ps1 -Suite core -Full    # 基础回归，仅显式手动全量运行
.\regression.ps1 -BuildOnly           # 仅准备 ShellBridge 镜像及符号，不执行测试
```

开发中临时测试放在 [tests/development/](Source Code/tests/development/README.md)，按模块/功能命名，在 [INDEX.md](Source Code/tests/development/INDEX.md) 登记命令、数量及启用/收尾条件。只在当前功能需要时运行，不默认加入稳定回归；功能完成必须决定提升稳定覆盖、合并重复、迁入压力专项或删除临时验证，并清理活动登记。

## 常用命令（Windows PowerShell，仓库根目录）

| 意图 | 命令 | 说明 |
| --- | --- | --- |
| 确认基线 | `git status -sb`、`git log -1 --oneline` | 编辑前先看；保留已有改动 |
| 运行系统 | `.\启动开发版.cmd` | 重新构建并打开可见 QEMU；先关闭旧开发窗口 |
| 只编译 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly` | 生成 启动镜像，不启动 VM |
| 无界面启动检查 | `node 'Source Code/tests/host/test-boot.js' 'Build Output/dev/runs/<本轮构建编号>'` | 使用 BuildOnly 目录，核对 启动镜像 和启动日志 |
| 编译并验证 Ring 3 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -VerifyOnly` | 转入 process 无界面专项，8 项，使用私有盘 |
| 执行客户机命令 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -Command 'uptime'` | 在私有无窗口 VM 中执行 |
| Shell 通道自测 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -SelfTest -Full` | 验证文本、文件、管道、状态及协议 |
| Shell 命令检查 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -SelfTest -Suite commands -Full` | 3 项真实 Shell 检查 |
| 全量基础回归 | `powershell -NoProfile -ExecutionPolicy Bypass -File .\regression.ps1 -Suite core -Full` | 按功能组合的回归，仅按需全量运行 |
| 查看回归结果 | `.\test-summary.ps1 -RunDirectory 'Build Output/dev/runs/<编号>'` | 不重跑，正常通过不展开；独立报告用 `-ReportFile` |
| 运行独立 CLI | `.\run.ps1 -Program /boot/clitest.xqtb -Arguments echo` | 严格进程，独立 stdout/stderr |
| 找接口 | `rg -n 'SYS_READ' 'Source Code/src32/task/process.cpp' 'Source Code/user/sdk.h'` | 替换符号和文件 |

日常启动检查先执行 `-BuildOnly`，再把该次输出目录传给 `tests/host/test-boot.js`。独立系统专项显式接收本次构建目录。GCC/Binutils 和 QEMU 路径不在环境中时，设置 `PAVONIS_TOOLCHAIN` 与 `PAVONIS_QEMU_DIR`，见 [环境说明](Source Code/docs/testing.md#环境要求)。

`node 'Source Code/verify-system.js'` 只运行 1 个宿主键盘逻辑检查，不需要 启动镜像；系统功能验收使用 regression.ps1。注册表变更运行 tests/host/test-regression-plan.js（12 项），报告选择变更运行 tests/host/test-report-summary.js --group selections（4 项）；路径相对 Source Code/。

发行启动文件在 `Source Code/release/`：将 `PAVONIS.img`、`Start PAVONIS.cmd`、`launch.ps1`、`check-data.ps1`、`new-data.ps1` 放在同一目录，从 启动镜像 启动，个人文件写入 `Data/data-ext2.img`。

Shell 宿主测试参数：`-ExpectedExitCode 1` 断言预期失败，`-TimeoutSeconds 5` 设置超时。报告在 `Build Output/dev/runs/shell-.../`。通道仅在 `-ShellBridge` 构建中启用。

## 系统地图（路径相对 Source Code/）

真机适配先读 [HP Compaq 6730b 硬件与 BIOS 基线](Documentation/HP-Compaq-6730b.md)，含实测串口、启动介质、内存地图和仍待验证的硬件条件。
从 Windows 协助操作真机上的 Pavonis OS 时，先读 [真机操作与交接指南](Documentation/Serial-Remote.md)，按现场状态接入串口、运行命令、传输文件并安全停机。
[14.9 HP 验收与构建证据](Documentation/HP-Acceptance.md)区分 SSD 开发版、普通版和只读救援盘。使用 [Windows 串口操作手册](Documentation/Serial-Remote.md)核对实际 Build ID；SSD 已安装，无需重复部署。
Stage 14 的实施顺序、日志开关、真机验收和交接见 [真机启动与双机调试计划](Documentation/Stage-14.md)。

32 位 x86 BIOS，单体内核，纯文字控制台。退役 GUI 调用、旧线程调用和 SYS_LEASE 保留编号，两种策略下均返回 `S_INVALID`。普通镜像通过 VGA 80×25 文字控制台自动进入 Ring 3 pvsh；pvsh 直接创建 gcmd 或从可执行挂载点启动程序（显式路径或 PATH 查找，默认 /boot:/apps），conhost 只启动并监督根 Shell。ShellBridge 镜像提供独立测试通道，并打包无界面 Shell / 会话探针 brokerqa。普通镜像自动启动 conhost.xqtb 和 pvsh.xqtb，日志依次确认 `PAVONIS CLI ready` 与 `CONSOLE SHELL ready`；US 键盘直接输入，文字屏幕仅显示 ASCII，UTF-8 文件数据保留。主循环依次推进 RTC、ShellBridge（启用时）、网络、用户线程。SYS_CONSOLE=0x150 仅授予内核启动的 conhost；普通或严格启动的相同程序也不能取得设备权限。

PAVONIS.img 是 BIOS/MBR 硬盘镜像，系统分区从 1 MiB 开始。开发、发行和验收默认 4096 MiB RAM、1 个虚拟 CPU；启动阶段的 64 MiB 临时映射保留。测试报告用 QMP 核对实际内存与 CPU；32 位非 PAE 仅管理 E820 在 4 GiB 以下的可用页，不保证安装 RAM 全部可用。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 开机文字 Shell | user/console_host.cpp、src32/console.cpp、task/process.cpp:SYS_CONSOLE、loader.asm | `node 'Source Code/tests/host/test-console.js' <普通 BuildOnly 目录>`；9 项，含阻塞空闲与键盘唤醒；追加 `--persistence` 为 3 项跨重启自动保存检查；契约 docs/text-console.md |
| 11.4 XQTB | tools/build-xqtb.js、tools/xqtb/、user/elf/、src32/task/xqtb.h、apps/；docs/app-dev-guide.md | `node 'Source Code/tests/host/test-xqtb.js'` 10 项。ShellBridge 构建使用 test-xqtb-system.js 11 项，均先 --list |
| 构建、引导 | build32.ps1、build-image32.js、src32/loader.asm、src32/kernel.cpp:kmain | `tests/host/test-boot.js <普通 BuildOnly 目录>`；1 项 |
| ext2 系统卷 | src32/fs/ext2/startup.cpp、memory_device.cpp、boot-layout.h | 普通 boot 1；稳定 test-ext2.js image 8 |
| ext2 镜像与只读内存设备（B0） | tools/ext2-image.js、build-image32.js、src32/fs/memory_device.*、boot-layout.h；契约 docs/ext2-images.md | `node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'` 8 项，先 --list、先 BuildOnly；含实际系统文件/空盘/跨组读取和 Debian fsck；新增单元构建两种镜像，镜像构造变化加普通 boot 1；仅副产物，启动调用者在 B/C 切换 |
| 物理页分配、启动页表 | src32/mm/page.cpp:page_init / kpage_alloc_contiguous、page_internal.h:BuddyZone、src32/mm/paging.cpp:paging_bootstrap / init_kernel_page_tables | 普通镜像无窗口启动，核对启动日志 |
| 可写文件缓存 | src32/vfs/io.cpp、mount.cpp、fs/ext2/mount.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/writable.js' <ShellBridge 目录>` 7 项，先 --list，组合 39 项见 TESTING.md |
| 大文件顺序读取测量 | src32/vfs/read_benchmark.inc | 按需 `node 'Source Code/tests/host/mm/page-cache/large-read.js' <ShellBridge 目录>` 1 项，先 --list |
| 文件缓存回收 | src32/mm/page_cache.cpp、task/scheduler.cpp、process.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/pressure.js' <ShellBridge 目录>` 6 项，先 --list，组合 43 项见 TESTING.md |
| 文件页缓存基础 | src32/mm/page_cache.h/.cpp、page.cpp:tryCacheFrame | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/test.js' <ShellBridge 目录>` 6 项，先 --list，页归属组合 34 项见 TESTING.md |
| 不可变系统卷缓存 | src32/vfs/cached_read.cpp、node.cpp、fs/ext2/startup.cpp | 稳定专项 `node 'Source Code/tests/host/mm/page-cache/system.js' <ShellBridge 目录>` 5 项，先 --list，组合 42 项见 TESTING.md |
| 内核 slab 缓存 | src32/mm/slab.h、src32/mm/slab.cpp、src32/mm/page.h:PageFrame | 普通启动与 process 核对启动自检；页归属变更加 images、anonymous，详见 TESTING.md |
| 内核通用堆 | src32/mm/kmalloc.h、src32/mm/kmalloc.cpp、src32/mm/page.cpp:heap_page_alloc / heap_page_free | 普通启动与 process 核对大小类、清零、多页精确兜底、释放及页归属，基线见 TESTING.md |
| 用户页表、权限和线程栈 | src32/mm/paging.cpp、src32/mm/uaccess.cpp:uaccess_prepare、src32/task/process.cpp:launch_policy / alloc_user_stack | `test-memory.js images <ShellBridge 构建目录>` 7 项，其中 `paging-a` 核对只读参数页、栈间隙和线程栈复用 |
| 多用户页表与动态地址窗口 | src32/mm/paging.cpp:paging_user_map、src32/mm/vma.cpp:vma_find_gap | 同一 `images`，其中 `paging-c` 核对跨页目录映射，`paging-c-oom` 核对页表失败回滚；VMA 选址按 TESTING.md 验证 |
| 加载器与用户栈 VMA 登记 | src32/task/process.cpp:launch_policy / alloc_user_stack、src32/mm/vma.cpp | `node 'Source Code/tests/host/test-memory.js' vma '<ShellBridge 构建目录>'` 2 项（`vma --list`）；组合见 TESTING.md |
| 范围事务与配额 | mm/range.cpp、mm/address_space.cpp、task/process.cpp | `test-ranges.js <ShellBridge 目录>` 2 项（先 --list）；验证回滚、门禁及退出接管，追加规则见 TESTING.md |
| 匿名内存 | src32/task/process.cpp:anon_map / startRange，mm/range.cpp、address_space.cpp | ShellBridge 中 `run -s /boot/fstest.xqtb anon-*` 系列；范围改权与部分解除映射按 TESTING.md 选 e1 / e2 |
| 用户态 slab 分配器 | user/heap.h | `node 'Source Code/tests/host/test-user-heap.js'`；20 项，先 `--list` 预览 |
| SDK 堆与线程同步 | user/runtime.cpp、user/sdk.h | `node 'Source Code/tests/host/test-memory.js' heap '<ShellBridge 构建目录>'`；7 项，先 `heap --list` 预览；选测组合见 TESTING.md |
| 内存范围与用户复制边界 | src32/mm/e820.h、addr.h、uaccess.cpp；docs/mm-access.md | `node 'Source Code/tests/host/test-mm-boundaries.js'`；10 项，`--list` 预览；系统验收按 images / anonymous 选测 |
| 用户缓冲区校验 | src32/mm/uaccess.cpp、src32/task/process.cpp | `regression.ps1 -Suite 'files,terminal'`；3 项，含文件、目录、管道和终端的坏指针；契约 docs/mm-access.md |
| 匿名页按需分配 | src32/task/process.cpp:anon_map；mm/address_space.cpp:AddressSpace::prepare / inspect；task/scheduler.cpp:interrupt | `test-memory.js anonymous <ShellBridge 构建目录>`；7 项 |
| 高页、XQTB 与匿名内存 | src32/mm/page.cpp、src32/mm/paging.cpp、user/elf/linker.ld | `tests/host/test-memory.js images <ShellBridge 构建目录>` 或 `anonymous <同一构建目录>`，各 7 项 |
| 调度、故障回收 | src32/task/scheduler.cpp:step / interrupt；task/process.cpp:serviceCleanup；src32/entry.asm | `regression.ps1 -Suite process`；8 项 |
| 系统调用与权限 | src32/api.h → src32/task/process.cpp:dispatchSyscall → src32/object.cpp；同步 user/sdk.h | `regression.ps1 -Suite policy`；契约 docs/os-interface.md |
| 内存回收优先级 | src32/task/process.cpp:launch_policy / SYS_RECLAIM_SCORE；src32/terminal.cpp:set_foreground | `regression.ps1 -Suite 'process,policy,shell-waits'` 14 项 + 普通启动 1 项；契约 docs/os-interface.md |
| 物理页水位与回收 | src32/mm/page.cpp:page_watermark；task/process.cpp:reclaimLowest；task/memory.cpp:serviceMemory / recoverUserPage；task/scheduler.cpp:step | `node 'Source Code/tests/host/test-memory.js' reclaim '<ShellBridge 构建目录>'` 9 项（`reclaim --list`）；OOM 恢复选测见 TESTING.md；契约 docs/mm-access.md |
| 双池水位、低端兜底与迁移 | src32/mm/page.cpp:page_watermark_low / page_watermark_high / page_alloc；src32/mm/paging.cpp:paging_user_migrate_low；task/scheduler.cpp:migrateLowPages | `node 'Source Code/tests/host/test-memory.js' pools '<ShellBridge 构建目录>'` 5 项（`pools --list`）；PTE 迁移变化加 images 7、anonymous 7、普通启动 1；契约 docs/mm-access.md |
| 分池丢弃与进程回收 | src32/task/reclaim.cpp:selectPurge、scheduler.cpp:reclaimLow、process.cpp:purgeOneRegion / reclaimLowest | pools 5、reclaim 9、purgeable 5；预算接入组合见 TESTING.md |
| 共享维护预算、候选索引与页表 present 计数 | task/reclaim.cpp、task/scheduler.cpp、mm/maintenance.h、mm/paging.cpp、mm/page.cpp | `test-maintenance.js <ShellBridge 目录>` 4 项（--list）；组合见 TESTING.md；准备/迁移/提交/清理及嵌套析构共用 256 单位；普通切片 64，单次 AVL 更新可按高度借用更大额度后立即让出，每批仍受 256 限制；普通范围由发起线程计费，退出清理可在前次派发实际时长内重复批次（无就绪线程时放宽，上限5ms）并优先服务/设备唤醒；事务门禁保护普通访问 |
| 进程组 | src32/task/process.cpp:createProcess / terminal::prepareCreate / reclaimLowest | `regression.ps1 -Suite 'process,cli,shell-waits'` 13 项、`reclaim` 9 项、普通启动 1 项；契约 docs/os-interface.md |
| 可丢弃匿名内存 | src32/task/process.cpp:anon_purgeable / anon_lock / purgeOneRegion；src32/task/scheduler.cpp:step | `test-memory.js purgeable <ShellBridge 构建目录>` 5 项、anonymous 7、reclaim 9、process 8、shell-waits 4、普通启动 1；契约 docs/os-interface.md |
| 地址空间所有权与增强空洞搜索 | mm/address_space.h/.cpp、mm/vma.cpp、task/process.cpp、mm/uaccess.cpp | anonymous 7、e2 6、普通启动 1；同一所有者贯通加载/触页/恢复/回收，追加规则见 TESTING.md |
| 统一分批清理与地址空间门禁 | task/process.cpp:serviceCleanup / serviceTransactions、object.cpp、task/wait.cpp | `test-cleanup.js <ShellBridge 目录>` 4 项（--list）；完成发布、门禁和退出接管，追加规则见 TESTING.md |
| 完成记录 | src32/task/process.cpp:serviceCleanup / SYS_PROCESS_CREATE / SYS_PROCESS_RESULT | `regression.ps1 -Suite completion`；契约 docs/os-interface.md |
| 进程完成阻塞等待 | src32/task/process.cpp:serviceCleanup / user_completion_result / waitCondition；tests/guest/completion_tests.cpp | `tests/host/test-completion-waits.js <ShellBridge 构建目录>`（6 项）；契约 docs/os-interface.md |
| 有限 CLI | src32/task/process.cpp:process_run_start、run_bridge.cpp、shell_bridge.cpp | `regression.ps1 -Suite cli` / `managed-cli`；run.ps1；契约 docs/bounded-cli.md |
| 目录授权与文件对象 | src32/filesys.cpp、vfs/open_file.cpp、task/process.cpp:ProcessCreateSpec；tests/guest/file_tests.cpp | `regression.ps1 -Suite files`；契约 docs/file-objects.md |
| 管道与标准流 | src32/pipe.cpp/.h、object.cpp、task/process.cpp:ProcessCreateSpec；tests/guest/pipe_tests.cpp | `regression.ps1 -Suite pipes`；契约 docs/stream-pipes.md |
| 管道阻塞读写 | src32/task/process.cpp:transfer_pipe / waitCondition、src32/pipe.cpp:pipe_release | `tests/host/test-pipe-waits.js <ShellBridge 构建目录>`（9 项）；契约 docs/stream-pipes.md |
| 对象等待中的用户缓冲区 OOM | task/memory.cpp:recoverUserPage、task/process.cpp:waitCondition、task/wait.cpp:observeMemoryWait / handleClosed、object.cpp:handle_close | `tests/host/test-memory-waits.js <ShellBridge 目录>`（13 项，先 --list）；共用原 WaitKey/期限/join 占用和清理路径，选测组合见 TESTING.md |
| 文本会话后端 | src32/terminal.cpp/.h、task/process.cpp:SYS_TERMINAL；tests/guest/terminal_tests.cpp | `regression.ps1 -Suite terminal`；契约 docs/terminal-sessions.md |
| 终端阻塞读写与组合输入等待 | src32/terminal.cpp:wakeWaiter、task/process.cpp:SYS_TERMINAL / SYS_STREAM_WRITE / waitCondition；user/sdk.h:TerminalWaitInput | `.\regression.ps1 -Suite terminal-waits`（11 项）；Shell 和 SDK 调用变化按 TESTING.md 追加；契约 docs/terminal-sessions.md |
| 阻塞等待 SDK 与 Shell | user/stream.h、user/sdk.h、user/pvsh.cpp:external | `tests/host/test-shell-waits.js <ShellBridge 构建目录>`（4 项，目录须含同次构建的 kernel-normal.exe）；契约 docs/os-interface.md |
| 根 Shell 直接创建 | src32/api.h、task/process.cpp、terminal.cpp；tests/guest/interactive_tests.cpp | `regression.ps1 -Suite interactive`；契约 docs/interactive-runs.md |
| Shell | user/pvsh.cpp、pvsh_parse.h、gcmd.cpp | `regression.ps1 -Suite shell-waits`；契约 docs/user-shell.md |
| Shell 作业、列表和重定向 | user/shell_jobs.h、pvsh.cpp、shell_redirect.h、output.h | ShellBridge 下 test-jobs.js 5、test-shell-chain.js 5、test-shell-redirect.js 9，按模块选择，普通控制台 --jobs 4、--pipeline 5，先 --list |
| edit 编辑器 | user/editor/ 下的 edit.cpp、editor_document.h、editor_history.h，共用 user/replacement.h，契约 docs/editor.md | test-editor.js 16、普通 test-console.js --edit 11；保存故障 test-edit-commit.js 1，均先 --list，组合见 TESTING.md |
| 前台终端 SDK | user/terminal_sdk.h、output.h、src32/terminal.cpp；docs/terminal-sdk.md | terminal 1，普通 test-console.js --sdk 7（先 --list --sdk），等待及前台改动按 TESTING.md 追加 |
| 常用命令与欢迎文本 | user/pvsh.cpp、gcmd.cpp、shell_commands.h、shell_banner.h | shell-commands（2 项，真实 pvsh/gcmd）；契约 docs/shell-tools.md |
| 用户配置与 Shell 配色 | user/config.h、shell_colors.h、shell_color_io.h、shell_highlight.h、pvsh.cpp | 新增 .conf 先读 [配置约定](Source Code/docs/config-files.md)。test-pvsh.js --colors 4，普通 test-console.js --colors 5，均先 --list |
| 行编辑与文本模型 | user/pvsh.cpp、line_edit.h、terminal_edit_model.h、terminal_model.h | tests/host/test-line-edit.cpp / test-line-model.cpp / test-terminal-model.cpp；契约 docs/shell-editing.md |
| 文件持久化 | src32/filesys.cpp → vfs/io.cpp → fs/ext2/write* → block_device.cpp | files 2 / persistence 4，真实双卷和冷启动 |
| 可写 ext2 后端（10.2 A） | src32/fs/ext2/write*.cpp、ext2.cpp、mount.cpp；契约 docs/ext2-write-order.md | 稳定 `test-ext2.js write` 19 项、`write-faults` 8 项、`write-order` 14 项，先 --list；含正式显式可写挂载、分配/文件/目录/属性/发布/回收、逐写故障及 WSL Debian fsck/往返。默认开机仍只读；不替代 B/C 的 Shell/PIO 集成。选测见 TESTING.md |
| 有界块设备与卷视图 | src32/fs/block_device.h/cpp、disk_limits.h；契约 docs/block-device.md | `node 'Source Code/tests/host/test-vfs.js' block`，6 项，大盘另选 ext2-system/large-disk.js 4 项，先加 --list；新增单元做 BuildOnly；实际初始化/旧卷筛选/提交变化才按 TESTING 追加启动/persistence；不代表真实ext2或实体PIO时序验收 |
| 运行时卷发现与身份选择 | src32/vfs/volume.h/cpp、fs/ext2/startup.cpp、tools/vm-volumes.js；契约 docs/volume-selection.md | 同一稳定VFS入口 `selection` 4项，先加 --list；旧来源/适配变化加persistence4，VM映射/身份变化加vm-config4；新卷不自动初始化，脚本probe不代表真实ext2格式校验 |
| 新 VFS 睡眠并发 | src32/vfs/node.cpp、io.cpp、path.cpp、synchronization.h；契约 docs/vfs-core.md | `test-vfs.js concurrency` 12 项（先 --list）；与 reference/path/range/prepare/cleanup/dirabi/sdk/client 共 45 项。构建两种镜像核对栈预算；非睡眠卸载影响夹具时另 isolation 4、普通 boot 1，共 50；正式 syscall/uaccess 已由10.1 B接入，故障注入留到C |
| 新 VFS 节点、挂载与观察 | src32/vfs/vfs.h、backend.h、mount.cpp、node.cpp、observation.cpp | `node 'Source Code/tests/host/test-vfs.js' reference`，6 项，先 --list；新增编译单元做 BuildOnly，仅接入启动时加普通启动；契约 docs/vfs-core.md |
| 新 VFS 路径、固定挂载与目录修改检查 | src32/vfs/path.cpp、mount.cpp、BackendOps.parent | `node 'Source Code/tests/host/test-vfs.js' path`，4 项，先 --list；挂载/引用生命周期或后端操作表变化加 reference 6 项；构建及启动追加规则同上 |
| 新 VFS 范围与修改/发布 | src32/vfs/io.cpp、NodeReservation、Stage | `node 'Source Code/tests/host/test-vfs.js' range`，6 项，先 --list；后端/引用/观察变化加 reference 6，命名空间检查变化加 path 4；专项说明 tests/host/vfs/README.md |
| 新 VFS 目录授权与可信来源 | src32/vfs/authority.h/cpp、filesys_acquire_directory 的纯权利判定 | `node 'Source Code/tests/host/test-vfs.js' authority`，3 项，先 --list；现有授权接入变化加 files/policy 4，交互委派变化加 interactive 1；对象生命周期变化另按 TESTING 追加 |
| 新 VFS 请求准备与执行 | src32/vfs/request.h/cpp、PreparedRequest、RequestAdapter | `node 'Source Code/tests/host/test-vfs.js' prepare`，3 项，先 --list；新增单元做 BuildOnly；真实 Object/syscall/uaccess 接入才按 TESTING 追加；不把宿主故障注入当作页表 OOM 验收 |
| 新 VFS 打开状态与两段释放 | src32/vfs/open_file.h/cpp、close_open_file / release_open_file_step | `node 'Source Code/tests/host/test-vfs.js' cleanup`，3 项，先 --list；新增单元做 BuildOnly；只有实际原 Object/filesys/完成发布变化才追加系统清理/进程，按 TESTING 选测 |
| 新 VFS 回收 fence、Object 等待与工作线程 | src32/vfs/reclaim.h/cpp、OpenFile、object.cpp | `test-vfs.js reclaim` 5 项；引用迁移组合 47 项，工作线程/开机组合 38 项，见 TESTING.md。真实 Object 等待由 process 开机自检覆盖；该 5 项为通用回收基础；实际 ext2 磁盘回收由 test-ext2.js write/write-faults 覆盖 |
| 新 VFS 目录 v2 | src32/vfs/directory.h/cpp、BackendOps.iterate、user/directory_v2.h、DirPageV2/DirEntryV2 | `node 'Source Code/tests/host/test-vfs.js' dirabi`，3 项，先 --list，含 i386 布局/SDK 编译；后端、请求、打开适配变化分别按 TESTING 加 reference/prepare/cleanup；不验证真实 ext2 |
| 新 VFS 文件 v2 与 SDK | src32/vfs/abi.h/cpp、BackendStat/CommitResult、user/file_v2.h、sdk.h | `node 'Source Code/tests/host/test-vfs.js' sdk`，5 项，先 --list，含真实 SDK 的 i386 编译；元数据/范围/准备/路径变化按 TESTING 加 reference/range/prepare/path；不代替真实syscall/uaccess/磁盘集成 |
| 新 VFS 用户态路径/目录/补全助手 | user/fs_client.h；契约 docs/fs-client.md | `node 'Source Code/tests/host/test-vfs.js' client`，3 项，先 --list；SDK/共享夹具变化加 sdk 5，目录格式变化加 dirabi 3；原始路径不先归一，完整匹配前缀及预算显式；普通Shell使用现行文件入口 |
| 键盘解码 | src32/keyboard.cpp | tests/host/test-keyboard.js（宿主逻辑） |
| 时钟与 RTC | src32/rtc.cpp、src32/task/process.cpp:SYS_TIME | `regression.ps1 -Suite rtc-driver` |
| 网络 | src32/net.h、src32/net.cpp:net_poll、user/netlib.cpp | `regression.ps1 -Suite network`（仅回环） |
| 日志 | src32/klog.cpp/.h | tests/host/test-src32-refactor.js --group diagnostics（4 项，先 --list） |
| QEMU 测试基础设施 | tools/shell-test.js、tools/qmp.js、tests/support/regression-vm.js | 按改动选择；verify-system.js 仅宿主键盘检查 |
| VM 配置（RAM、CPU、QMP 身份） | tools/vm-config.js | `node 'Source Code/tests/host/test-vm-config.js'`；4 项，`--list` 预览 |
| 分配失败注入 | src32/mm/test_fault.cpp | 仅 ShellBridge 构建含此后端，由只读探针绑定页目录后定向注入；契约 docs/mm-access.md |

task 子系统契约见 [task-subsystem.md](Source Code/docs/task-subsystem.md)。C ABI 入口在 task/entry.cpp；调度/中断在 task/scheduler.cpp，Thread 等待成员在 task/thread.cpp；加载器持有源节点引用，按页读取并核对源版本，不共享整文件加载缓冲。

## 关键边界

- 构建与加载只支持 Pavonis ELF32，映像位于参数页之前，链接基址 `0x40000000`。主栈预留 1 MiB，工作栈默认 16 KiB、可选 4 KiB–1 MiB 页对齐长度，两类栈创建时只填栈顶一页，其余按需填充，下方均有 16 KiB 无映射 Guard VMA。主栈顶为 `0x80105000`，主栈与整页 BSS 均按需补零，不占匿名/工作栈共享配额。主栈与 BSS 验证并入 test-xqtb-system.js，稀疏驻留由 images 覆盖，先 --list，选测见 TESTING.md；工作栈使用 AddressSpace 动态空洞及低区回退。拒绝不支持的 Note 版本与资源回收由 process 专项覆盖
- `tools/build-user.js` 为内置 Ring 3 C++ 程序及 SDK 运行时启用 Clang `-fstack-clash-protection`。编译选项变更时，核对 4 KiB 逐页探测指令，运行线程、进程与 Shell 等待、普通控制台共 29 项，映像边界变化加 images 7 项，详见 TESTING.md
- AddressPolicy 默认 128 份匿名分配、512 个片段，显式记录使用非回绕 64 位身份；预留/匿名驻留各有独立策略与计数。匿名选址优先 `[0x80105000, 0xFF800000)`，不足时回退到参数区之前并避开实际映像。仅参数/主栈窗口永久布局保留。ANON_MAX_BYTES 为 USER_END - USER_BASE 的 ABI 请求上界，约 2039 MiB 首选容量单列 ANON_PREFERRED_BYTES；实际申请仍受连续洞限制。范围操作接入同一事务/门禁/退出清理，整份解除不申请新元数据。按实际接口选测，见 TESTING.md
- `SYS_ANON_MAP=0x14e` 通过 EAX 返回非零页对齐地址或 `0xffffffe0..0xffffffff` 中的错误编码。SDK `AnonMap` 返回 `u32`，用 `AnonMapStatus` 解码。返回约定变化按 TESTING.md 选测
- 用户缓冲区先核对活动 CR3、完整 VMA 覆盖和 PTE 权限，再为匿名 VMA 分配后备页。跨相邻且权限足够的 VMA 合法。匿名驻留计数为 `u32`，VMA 含子树空洞摘要，进入 i386 128 字节 slab 类；Process 只持有一份 AddressSpace。选测见 TESTING.md
- SDK 堆提供 16 字节对齐，1–4080 字节使用 64 KiB slab，更大请求独立映射。每进程最多缓存 4 个 hot 和 12 个 cold 空 slab，预留失败时优先归还 cold 映射。契约见 [mm-access.md](Source Code/docs/mm-access.md#用户态堆)
- 正式 VFS 为 ext2：活节点按需分配，16 个挂载，名称 255 字节、路径缓冲 4096（含 NUL）；长度/位置 u64，单次 I/O 64 KiB。Stage 替换 inode；目录提交要求 FS_COMMIT。旧 RAM 节点树、整文件 syscall、v1 结构/SDK 和 SINODSK1 快照已删除，旧编号拒绝。
- 独立块设备卷视图按 u64 检查设备、卷及字节范围，ATA 按请求选择 LBA28 或 LBA48，硬盘要求 512 字节逻辑扇区，单次65536字节；读可不对齐，非对齐写入拒绝。只读不进入写/flush，部分错误保留已确认字节数，不自动重试或刷新。单扇区 PIO 按 READ/WRITE/FLUSH 阶段等待 IRQ，通道 Mutex 串行化；最多129次读或128次写，绝对期限与复位/停用见 docs/block-device.md。块 I/O 可睡眠，只允许 IF=1 的线程上下文。
- vfs/volume 从运行时设备/MBR 主分区或显式裸卷发现边界，坏表不回退，GPT/扩展布局不支持。系统 ext2 只读根，数据卷挂 /home；数据失败回退只读工作区并显示原因。开发/发行用独立 data-ext2.img，已有 data.img 原样保留；不自动格式化未知盘。首次创建默认 1 GiB 稀疏盘（4 KiB 块，PAVONIS_DATA_MIB 可指定），测试模板仍为 16 MiB。
- 新目录 v2 为 40 字节页头、24 字节记录头，名称/NUL/补零按 8 字节对齐，最长记录 280 字节。每页一次 `BackendOps.iterate`，由 `DirectorySink` 限制最多读取 64 KiB 目录数据；提交记录或跳过空槽的内部位置严格前进。页满、扫描额度不足或出错时先返回已验证的安全前缀。枚举无需逐项 stat/load，SDK 对 Again 最多自动重试两次。所有正式调用者只执行 v2。
- 文件 v2 的 Io/Stat/Stage/Commit 为 32/56/32/56 字节；位置、长度、分配量、身份、change/确认序号为 u64。读写先返回已确认字节数，零进展时才返回原错误；按返回值续传，追加仍使用 offset=0。allocated_bytes 来自后端，commit 成功必须给出非零后端序号。Stage 的重复确认和 Changed 保留历史结果，目录每次提交所在卷。新核心按参数大小先拒绝 v1，不新增兼容执行路径；Stat/Publish/Commit/DirectoryCommit 的整个头先准备为可读写，错误报告遵守 v2 契约。
- pvsh 使用进程级 Chdir/GetCwd，fs_client 同步显示及补全缓存。进程只有一个授权根和当前目录。Shell 从 /home/user 启动，提示符显示 ~，普通程序用 CreateChild 继承根和 cwd。显式目录操作保留授权根边界。默认一次会话分配约57 KiB，目录缓冲4096、候选缓存128、扫描16384记录/256页；超候选预算继续计算全部匹配 common，并显式报告 more，扫描失败不修改行/cwd。单根目录 Shell 验收用 test-console.js --namespace（4 项，先 --list）。Shell 输入行最多 1023 字节，动态 argv 与 envp 合计 128 KiB（含两张指针表）；助手契约见docs/fs-client.md。
- 64 个用户进程，另有独立内核进程槽；全局 1024 个稳定线程槽，每进程 64 条记录（含首线程和 EXITED），24 句柄
- 每线程内核栈 8 KiB 可用，槽底 4 KiB 保护页不分配物理页。两张栈页逐页分配，优先高端池，由调度上下文回收。低端回收同分排序只计来自低端池的栈页。构建检查 6 KiB 栈预算，验收按 TESTING.md 选测。
- 原地睡眠及终止解栈专项 `test-kernel-sleep.js <ShellBridge 目录>` 3 项，先 `--list`。Terminating 允许内核解栈但禁止返回 Ring 3；最后一个内核调用栈退出后才进入 Cleaning。系统调用保存现场后开 IRQ，内核不可抢占。详见 TESTING.md。
- task::step 按三类六级、每级普通/设备唤醒 FIFO 的总长度快照限制候选，至多派发一个线程；设备/锁唤醒仅在剩余时间片非零时优先，睡眠不刷新额度；对象等待按索引/代数/原因定位，Yield/等待/有限运行期限使用可撤销堆，退出进入独立回收队列，不在正常调度/唤醒中全扫线程。主循环 IF=0 复查后调用 idle_halt（sti/hlt/ret）。仅空闲策略变更选 process 8 + shell-waits 4 + 普通启动 1，网络/RTC 待办变化各加 1；就绪、对象等待或定时队列的公共路径变更选 process 8 + 三类 waits 26 + shell-waits 4 + 普通启动 1 + test-task-queues.js 6（--list），合计 45。task_schedule_stats 为 68 字节宿主观察布局，不是用户 ABI。
- 所有修改命令在成功提示符前执行 DirectoryCommitV2；发布与持久化分别报告。没有手动 sync 命令；/boot 只读。非清洁盘由停止 VM 后的宿主 check-data.ps1 / Debian e2fsck 检查，失败阻止启动，不自动 -y。
- 启动布局见 `src32/boot-layout.h`。MBR 后为 4 KiB loader 和最多 380 KiB 内核。BIOS EDD 通过 0x70000 缓冲区分批加载，IDE 唯一匹配时由内核按需读取只读系统卷，其余情况在 E820 可用直映区高端预载实际 ext2 内容。页池从 4 MiB 开始。普通构建的 `test-boot.js --disk` 和 `--demand` 各 8 项，先加 --list。
- Feature 掩码 268427247（26 个已实现机制，含 FEATURE_SYSTEM_SNAPSHOT=134217728、 FEATURE_STARTUP_VECTOR=67108864、 FEATURE_PROCESS_FS=33554432、 FEATURE_FOREGROUND_JOB=16777216，退役BOUNDED_RUN并新增PROCESS_CREATE，含 SYS_MPROTECT=0x15b、SYS_ANON_UNMAP_RANGE=0x15c、FEATURE_MPROTECT=1048576、FEATURE_MPROTECT_RANGE=2097152、FEATURE_ANON_UNMAP_RANGE=4194304），含 FEATURE_EVENT_WAIT=32768、FEATURE_THREAD_JOIN=65536、FEATURE_RECLAIM=131072、FEATURE_PROCESS_GROUP=262144、FEATURE_PURGEABLE=524288；SYS_EVENT_WAIT_BLOCK=0x151，THREAD_CREATE/JOIN/DETACH/EXIT_CODE=0x152..0x155，SYS_RECLAIM_SCORE=0x156，SYS_PROCESS_GROUP=0x157，ANON_PURGEABLE/LOCK/UNLOCK=0x158..0x15a。Event 专项 `node 'Source Code/tests/host/test-event-waits.js' '<ShellBridge 构建目录>'` 为 8 项（--list）。线程专项 `test-thread-waits.js <ShellBridge 构建目录>` 8 项（--list）；由 probe.xqtb 覆盖 v2 参数/帧、结果/栈回收、超时/输出失效、单消费者与拒绝外进程 TID、detach/复用及退出清理，按实际接口变化追加覆盖，详见模块指南。
- 回收优先级独立于 CPU 调度。可信启动 conhost 为 −800，兼容进程默认 200，独立严格进程默认 400，带交互 CliInfo 的进程按终端前后台在 0 与 200 间切换。兼容且至少有一项能力的进程可查询自身评分，并在 0–400 内调高。
- 独立启动、宿主 managed run 和新终端会话根进程以自身完整 PID 为组号。`SYS_PROCESS_CREATE` 创建的普通子进程继承调用者的组及评分加 100，评分限于 0–400。交互命令各自建立以完整PID为号的作业组，普通后代继承；Shell单独一组。`SYS_PROCESS_GROUP` 已退役；进程组由内核维护、宿主观察验证。
- 物理页水位按全局或各池已发布页数计算。全局 LOW 和 CRITICAL 限制评分 400 的新匿名区。low 为 CRITICAL 时先按实际低端收益丢弃，再尝试搬迁低端私有匿名页，迁移结束或暂停后仍临界才回收进程。high 单独受压只触发定向丢弃。每轮最多丢弃一块区域或选择一个进程，同组其他合格成员下一轮释放。
- 负分及有效内存准备请求的进程受终止保护。Ring 3 匿名页、工作栈页与页表 OOM 进入线程内嵌请求，页表按 low 资源域恢复，不依赖全局临界。每请求实际补页至多重试 4 次；服务轮数保护按全部用户地址空间及片段几何计算，预留最多一张页表和一张数据页，取消/退出立即归还。缺页和 syscall 缓冲准备在调用栈上原地睡眠，醒来复查完整范围；对象等待复用原 WaitKey、绝对期限、通知交接及 join 占用，关闭通过预置观察索引唤醒内存子阶段，其余 OOM 沿既有 `S_NOMEM` 返回，无效映射返回 `S_INVALID`。丢弃保留预留与配额，重新落零页后 `AnonQuery` 仍返回 `S_CHANGED`，直到持锁重建并重新标记。详见 [内存契约](Source%20Code/docs/mm-access.md)。
- 首线程、用户工作线程和内核线程共用全局创建核心；TID 为每槽 20 位代数加 11 位非零槽号，失败预留不耗代数、末代释放后退役。Join 记录内嵌线程槽，不消耗私有 Object；主线程与内核线程不可被用户 Join。ThreadCreateSpec 为 28 字节 v2（末字段 stackBytes，0 表示默认）。定时堆按全局线程槽加进程节点定容，回收资格/低端评分与设备退出待办使用计数，实际链表按预算清理。
- PID 是正整数 `(每槽 24 位代数 << 7) | (进程槽 + 1)`，仅完整比较；失败预留不消耗代数，资源回收完成才复用槽。Object 为每槽 32 位不回绕代数；Handle 保持 `(23 位 cookie << 8) | (句柄槽 + 1)`，cookie 按槽号全局计数、均衡选空槽，不按进程重置。达到末代后退役/返回 S_LIMIT，详见 [identifier-lifetime.md](Source Code/docs/identifier-lifetime.md)。PID 专项 `test-pids.js <ShellBridge 目录>` 8 项、宿主 `test-identifiers.js` 6 项（均 --list），追加条件见 TESTING.md。
- 网络使用回环接口
- 严格策略（caps=0）默认拒绝，按白名单授权；兼容策略保留旧应用访问
- 管道读写、完成记录查询、终端字节读取、交互命令结果和手动复位 Event 支持显式线程级阻塞，超时为 0 表示无限等待，有限等待最多 60000 tick；Event 查询保留非阻塞，SDK 为 pavonis::event

## 设计检查

新增机制或修改接口时，方案先回答下列四项再实现；审计按同样四项检查。

- 前人做法：先查 Linux、xv6、BSD、Windows NT、SerenityOS 等如何解决同类问题，写明参考的具体机制、已知缺陷，以及采纳、改造或不采纳的理由。已有成熟方案的问题不从零设计。
- 单向门：系统调用语义与返回约定、ELF 头和 Pavonis Note、用户地址布局、PID/TID/句柄编码、ABI 结构和磁盘格式一经依赖难以更改，对照后续 2–3 个阶段检查是否掣肘；内部实现保持最简。
- 迁移收尾：在新机制所在阶段迁移全部旧调用者并删除旧路径，不新增与旧入口并存的替代入口。兼容回退只为确实独立发布、仍需支持的旧版本保留。
- 真实调用者：面向应用的新机制写明正式路径上的调用者；暂时没有时写明接入的具体阶段，不以"有需求再接入"收尾。测试注入等专用设施除外；构建后从不运行的探针删除。

## 新代码约定

新增实现使用 freestanding C++17、显式底层类型的 enum class，优先 namespace 与职责明确的成员函数。控制语句均带 `{}`；C ABI/汇编边界使用 extern "C"，内部保持 C++ 链接。禁止异常、RTTI、STL、宿主运行库及隐式动态初始化；局部 RAII 只能用于不分配、不阻塞的资源管理。task/internal.h 仅供 task 实现，跨模块使用 task/task.h。

## 提交与推送

仅在用户明确要求时 push，并核对目标：origin 是 AKN fork，upstream 是原项目。结束时报告实际验证结果；修改入口、限制或测试命令时同步更新此页。

内核 init、磁盘等待、睡眠锁和 ext2 卷锁验收见 tests/TESTING.md；稳定专项 test-disk-waits.js 接收本轮 ShellBridge 与普通目录，4 项。数据卷不可用时以系统卷的只读工作区继续启动；主循环处理 ShellBridge 控制包，普通命令由独占缓冲的内核线程执行。

工作栈驻留和准入专项 `test-stack-memory.js` 4 项；ps 页数为匿名加工作栈驻留，全局回收按全部用户驻留、页表和实际内核栈页比较。Low/Critical 背景进程不新增线程。门禁只在安全用户边界停车，持锁内核路径先解栈；有等待者的事务之间先 FIFO 让出。调度按校准 TSC 累计执行周期，睡眠不计费。实际设备阻塞的终止进程满 100 tick 后允许转选，其他受害者仍串行清理。VFS 路径只核对沿途目录移动版本，核心最多 8 次重查；挂载检查与目录移动/删除互斥。相关选测均见 TESTING.md。

通用创建 CreateProcess/ProcessCreateSpec（92 字节 v1，兼容 72/76/80 字节前缀，startup_flags 支持 STARTUP_VECTOR=1 与 INHERIT_FS=2），request_id 必须为零，job=PROCESS_NEW_JOB 仅限根 Shell。完成记录 72 字节 v2、CliInfo 3168 字节 v2，仅旧布局 argv 3072/16。SDK CreateProcessVector 默认传当前导出环境，普通镜像私有 hello 用 test-console.js --startup 1 项。ManageProcess 按完整 PID 核对父进程和会话管理者，完成对象仅 WAIT。FS_EXECUTE=256，工作区默认不带执行权。独立 test-process.js management 9 / create 4 及分步选测见 TESTING.md。契约见 docs/process-management.md。旧 Spawn/Kill/Cancel/Processes/Run 系列、TERM_DESKTOP_RUN 和终端操作 12–16 退役。

文件流重定向通过 Shell 打开并委派，`>` 原地截断，`>>` 追加，echo 与其他命令一致。user/output.h 提供借用缓冲、短写续传和等待输入前刷新。展示内建可作为前台管道首段，写满 64 KiB 时撤销，不阻塞停放中的读端。契约见 Source Code/docs/user-shell.md。
前台组收尾期间重复取消不结束 conhost。全屏应用使用 pavonis::terminal::Screen，TERM_FOREGROUND_INFO/MODE=23/24，按 input_epoch 校验，ORDERED 只与 PROCESSED 联用，可加 CAPTURE=16 接管 Ctrl+C/D，队列 64 项，fg 后收到 Key::Resume 并由应用重绘。conhost 用 TERM_DISPLAY 在排完旧输出后处理 S_CHANGED 交接标记。绘制由 conhost 的 64 位逻辑单元转换到 VGA，应用不访问设备。

作业控制契约见Source Code/docs/job-control.md；TERM_PROCESSED=4，原始Ctrl+C为TERM_KEY/value3。pvsh 用 ContinueJob 放行、WaitJob 等整组清理，ConsoleWait 只监听设备、终端与根 Shell 完成；test-jobs.js5及按修改范围选择的组合，见TESTING.md。

可信conhost固定系统类，其他用户进程四级反馈（2/4/8/16tick累计额度，400tick代数提升）；回收评分不参与CPU调度。ProcessInfoV2为168字节并保留152字节前缀。调度字段/延迟专项2项（--latency单选1），控制台负载专项1项，完整分步选择见tests/TESTING.md，契约见docs/task-subsystem.md。

内存等待者参与受害者选择，选中申请者只失败其请求；有存活作业时Shell受保护，OOM完成detail=1（72字节不变）。普通范围在线程内分批合作让出；退出清理按前次实际派发时长配额，无就绪线程时放宽、上限5ms，批次至多256单位。conhost由内核init监督，短于1秒退出时退避1秒。新增控制台/性能/宿主分组选测与4项 diagnostics见tests/TESTING.md。

10.2 C 当前入口：tests/host/ext2-system（各组先 --list，数量见 TESTING.md）；ext2qa、固定隔离夹具与 development/ext2* 已删除。ShellBridge 不提供内核文件 Shell，宿主文件准备由 fstest 显式 v2 夹具承担。11.5 已完成普通文件干净页缓存，写入与提交仍同步执行。

发行启动器专项：`node "Source Code/tests/host/test-release.js" <本轮普通 BuildOnly 目录>`，2 项，先 `--list`。直接运行发行 launch.ps1 的无窗口测试模式，覆盖新目录实际盘映射、中文路径非清洁盘修复及可写屏幕；使用私有目录和独立 QMP 端口。该入口必须运行真实启动器，不能由 specialty.js 的 ShellBridge VM 启动替代。
