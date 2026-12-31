> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# 构建与测试

日常 AI 选测先读 [模块与命令指南](../tests/TESTING.md)，只读相关条目；本文用于环境、构建和具体操作。开发中专项使用 [临时测试目录](../tests/development/README.md)，活动项登记在 INDEX 中。

## 日常开发

仓库根目录运行 `启动开发版.cmd`（调用 `dev.ps1`），完成编译、生成 启动镜像 并启动 QEMU 可见窗口。

| 意图 | 命令 | 说明 |
| --- | --- | --- |
| 编译并启动 | `.\启动开发版.cmd` | 重新构建并打开 QEMU 窗口；先关闭旧开发窗口 |
| 只编译 | `dev.ps1 -BuildOnly` | 生成 启动镜像，不启动 VM |
| 编译并验证 Ring 3 | `dev.ps1 -VerifyOnly` | 转入 process 无界面专项（8 项），使用私有盘 |

构建产物在 `Build Output/dev/runs/<构建编号>/`。标准 VGA 的 QEMU 优先显示 160×50 文字控制台并自动进入 pvsh，依赖 0xb8000 的专项用 Cirrus 走 80×25 回退，键盘使用 US 布局。启动和中断信息写入 `kernel.log`。文字控制台的 9 项基础检查和 3 项跨重启自动保存检查见 [text-console.md](text-console.md)。

开发/发行/默认共享VM使用数据盘 IDE0、启动硬盘 IDE2（bootindex=1）。开发verification.json及共享shell-report.json保存经QMP核对的volumeMap；发行Data/volume-map.json只记录启动映射。共享shell.run的显式isolated配置可将其他大小夹具复制到本轮私有目录并挂到IDE1/3，必须指定只读属性；默认入口不接受额外盘。此映射不作为UUID或文件系统证据，选择/隔离接口见 [volume-selection.md](volume-selection.md)，现有构建可复用而不按几何重编译。

## 测试源码位置

- `tests/host/` 存放宿主 C++ 检查、Node.js 套件和 PowerShell 验证入口。
- `tests/guest/` 存放编译为 XQTB 的独立测试程序。`tools/user-programs.js` 维护源码与镜像内程序名的对应关系。
- `tests/development/` 存放显式登记的开发中专项，不加入默认稳定回归；完成后逐项提升、合并、迁入压力或删除。
- `tests/support/` 存放测试夹具和套件辅助模块。构建、发布与测试共用的宿主工具仍在 `tools/`。

## 无界面启动检查

从仓库根目录运行 `dev.ps1 -BuildOnly` 后，把该次输出的构建目录传给：

```powershell
node 'Source Code/tests/host/test-boot.js' 'Build Output/dev/runs/<本轮构建编号>'
```

检查该目录内 PAVONIS.img 的哈希、MBR 和 ext2 系统分区。随后从 IDE 硬盘启动私有 VM，通过内核日志确认构建编号、ext2 系统卷挂载、计时器中断和启动完成。检查普通镜像的 ShellBridge 隔离。每次执行使用从模板复制的私有 ext2 数据盘，日志保存在构建目录下的 `boot-*`。此入口仅使用日志，无键鼠和截图操作。

## 发行启动器

`release/Start PAVONIS.cmd`、`release/launch.ps1`、`release/check-data.ps1`、`release/new-data.ps1` 与 `PAVONIS.img` 放在同一目录。
启动器从 启动镜像 启动，首次运行通过 new-data.ps1 创建默认 1 GiB 的稀疏 ext2 盘（4 KiB 块，首次启动前可设置 PAVONIS_DATA_MIB，范围 16–524288 MiB），路径为 `Data/data-ext2.img`；保留旧 data.img。Shell 成功修改后自动提交；提交失败明确报告，不提供手动 sync。

## 环境要求

- **宿主**：Windows，WSL Debian（见 [用户程序构建](app-dev-guide.md)），Clang/LLD、Windows LLVM-MinGW，Node.js，源码包含 NASM 3.02
- **环境变量**：`PAVONIS_LLVM`（Windows LLVM-MinGW 目录）、`PAVONIS_QEMU_DIR`（QEMU 目录）
- **客户机**：32 位 x86，4096 MiB RAM、单核，标准 VGA 文字模式，PS/2，BIOS/MBR，ATA IDE
- **重新生成 ext2 样本**：WSL Debian（已验证 e2fsprogs 1.47.2），需要 loop 挂载权限、e2fsprogs、util-linux、coreutils/findutils、Perl、acl、attr；脚本在 `/root` 私有目录创建稀疏文件，不操作实体盘。ACL 样本使用 ext4 驱动挂载 ext2 格式。只读样本解析可使用仓库压缩样本离线验证；Linux 互操作、fsck 和非清洁盘恢复检查要求 WSL；命令与二进制清单格式见 [ext2 专项](../tests/host/ext2-system/README.md)。

构建检查内核不超过保留扇区推导的容量（当前 380 KiB，见 [boot-image.md](boot-image.md)）、BSS 在保留页表之前、用户程序通过 ELF32 和 Pavonis ABI 校验。

## Shell 命令通道测试

从仓库根目录：

```
powershell -NoProfile -ExecutionPolicy Bypass -File .\test.ps1 -SelfTest -Full
```

构建带命令通道的专用 启动镜像，在私有无窗口 VM 中运行自测。参数：

- `-Command 'uptime'`：执行单条命令
- `-SelfTest -Suite commands -Full`：3 项真实 Shell 命令集成检查
- `-ExpectedExitCode 1`：断言预期失败
- `-TimeoutSeconds 5`：单命令超时

报告和输出在 `Build Output/dev/runs/shell-.../`。通道仅在 `-ShellBridge` 构建中启用，普通开发构建不启用。

## 基础回归与独立持久化检查

日常开发先做普通镜像启动检查，再选与修改直接相关的专项。完整基础回归按需运行：

```powershell
.\regression.ps1 -Suite core -Full
```

`core` 由 22 个功能组、85 个用例组成，包含基础设施、RTC、Shell 通道/命令、进程、策略、完成记录、CLI、文件、管道、文本会话、交互代理、独立持久化及测试器失败拒绝。宿主程序验证终端和编辑模型，系统接口由私有 VM 验证。

独立验证持久化：

```powershell
.\regression.ps1 -Suite persistence
```

共 4 项：通过无界面探针和命令通道提交二进制、文本数据，宿主核对 ext2 镜像中的精确字节，再用同一 启动镜像 和私有盘副本冷启动读取。

两种选择都会构建带 ShellBridge 的新 启动镜像，保存同次构建的符号。报告位于 `Build Output/dev/runs/regression-.../regression-report.json`。

## 读取结果

统一回归查看摘要，不重跑：

```powershell
.\test-summary.ps1 -RunDirectory 'Build Output/dev/runs/<本轮编号>'
```

独立专项显式指定本次报告文件，不在构建目录中自动猜测“最新报告”：

```powershell
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<构建编号>/memory-anonymous-report.json'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<构建编号>/<专项目录>/shell-report.json'
```

cleanup、maintenance、ranges、event-waits、thread-waits、memory-waits、pids、kernel-sleep 专项一开始就在构建目录写入状态为 FAIL 的 `<专项>-report.json`，全部通过才改为 PASS；失败时记录第一个失败原因和已执行用例的状态。process、jobs、scheduling、stack-memory、memory-performance、task-liveness 专项和 `test-memory.js` 各模式只在全部通过后写这个文件，失败时旧文件不会更新，应读取本次 `<专项目录>/shell-report.json` 和命令输出。

成功只读取摘要；失败只查看列出的失败用例和对应日志片段。脚本不展开通过项的输出；最多展示三条失败用例详情，每条文本截断到 360 字符。不存在、损坏、空列表、重复 ID 或未完成/失败状态均返回非零。统一回归模式同时检查注册表选择、用例身份和报告中的构建标识；独立模式只核对已保存的状态与数量，不替代专项的计划或构建身份验证。两种模式都不重新验证当前源码/启动镜像；旧报告不能用作当前改动的验收证据。

## 独立功能套件与组合

```powershell
.\regression.ps1 -Suite process
.\regression.ps1 -Suite files
.\regression.ps1 -Suite 'policy,files'
```

`process` 为 8 项（含自己的冷启动），`policy` 为 2 项，`completion` 为 5 项，`files` 为 2 项（含自己的冷启动），`cli`、`pipes`、`terminal`、`interactive` 各 1 项；`managed-cli` 为 12 项。逗号组合共享同一次构建，各业务组仍在独立空白私有 VM 中执行。读回组只能使用自己写入组的私有盘副本，原盘哈希必须不变。未知名称在构建前拒绝；重叠选择按固定用例 ID 合并，每个用例只运行一次。

目录职责：

- `tests/host/suites/`：按功能组织的业务用例，禁止调用其他业务套件。
- `tests/support/guest-context.js`：命令通道、探针、资源计数和内存检查。
- `tests/support/regression-suites.js`、`regression-catalog.js`：组合关系、业务入口、显式冷启动种子。
- `tests/host/test-core.js`、`tests/support/regression-vm.js`：调度、私有 VM 生命周期、构建身份及结果检查。
- `tests/support/specialty.js`：独立专项共用的启动入口，核对构建身份与符号、运行私有 VM、写报告；专项脚本只提供名称、用例清单和业务套件。

报告按独立业务组展示；格式版本为 4，包含计划总数和实际执行的固定用例 ID。`test-report-summary.js --group contracts|selections|io` 分别验证 18/4/12 项报告契约，默认全部 34 项；日常按修改范围选组。

## 用例计划、数量限制与压力测试

```powershell
.\regression.ps1 -Suite 'process,files,process' -List
.\regression.ps1 -Suite stress
```

`-List` 只显示去重后的组、固定 ID 和用例数。默认总计最多 50 项、单组最多 20 项；超过时在构建前拒绝。用户显式手动全量运行可用 `-Full`，开发步骤自动验收仍遵守约定上限。`core` 需要这个显式全量参数；基础设施 20 项、通道 6 项及命令集成 3 项可单独选测。普通单命令 `test.ps1 -Command ...` 不受整套自测影响；`test.ps1 -SelfTest` 同样先检查数量。

`stress` 有 9 项，包括一次基线准备和八次恢复。默认场景为 4 GiB 单核。OOM 检查使用测试镜像中的定向失败注入。

每次探针执行计作一个用例，内部断言不单独计数。全部入口与数量见 [test-catalog.md](test-catalog.md)。

## 独立 CLI 运行

```
powershell -NoProfile -ExecutionPolicy Bypass -File .\run.ps1 -Program /boot/clitest.xqtb -Arguments echo -InputFile .\input.bin
```

构建新 启动镜像，在严格进程中运行单个程序，取得独立 stdout/stderr 和最终状态。输入 ≤ 4 KiB，详见 [bounded-cli.md](bounded-cli.md)。

## 宿主键盘检查

```powershell
node 'Source Code/verify-system.js'
```

此入口运行 `tests/host/test-keyboard.js`，编译 `keyboard.cpp` 检查扫描码解码（1 个宿主程序）。

## src32 基础设施契约测试

```
node 'Source Code/tests/host/test-src32-refactor.js'
```

4 项独立 diagnostics 检查（先 --list），验证 klog 字节/十六进制输出和源码不变。旧 storage-core/storage-admission 已随 RAM 快照实现退役。

## 内存与阻塞等待专项

独立系统专项的完整分类、命令、数量见 [测试目录](test-catalog.md#独立系统专项qemu)，选测条件见 [模块指南](../tests/TESTING.md)。它们使用显式指定的同次 ShellBridge 构建和私有盘，按提示记录本次报告路径。

Shell 等待专项需要同次目录中的 `kernel-normal.exe`。没有匹配构建时先运行 `regression.ps1 -BuildOnly`，准备 启动镜像 和符号而不连带运行其他测试。此开关单独使用，不与 `-Suite`、`-List` 或 `-Full` 混用。普通启动仍使用 `dev.ps1 -BuildOnly` 的非桥接镜像。

## 测试约定

- 日常验收范围：启动、严格进程、文件与持久化、流与会话、Shell
- 每个开发步骤最多运行 50 项相关测试
- 运行前确认用例数；成功只读取摘要，失败才查看对应日志片段
- 专项 VM 测试使用独立测试盘，不用日常开发盘

## 限制

- 无硬件在环、外部网卡/互操作测试
- 无安全认证或全面的畸形映像模糊测试
- 快照存储有有界目录/文件数，无断电硬件模拟器

### 可写 ext2 的 Linux 验收环境

B0 镜像生成验收为稳定 `node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'` 8 项（先 --list），生成 ext2 结构使用 Windows/Node，用户程序编译需要 WSL Debian；此专项的宿主程序还需要 Windows LLVM-MinGW、WSL Debian root、e2fsprogs 和 drvfs 挂载权限。`tests/host/ext2/image/test.js` 仅挂载本轮私有输出目录，执行 `e2fsck -fn`，返回非零即失败，不修复、不挂载镜像、不修改用户数据盘。本轮保存检查脚本、Linux 版本、各镜像 fsck 日志及 SHA256。生成格式和容量边界见 [ext2-images.md](ext2-images.md)。

稳定 `node 'Source Code/tests/host/test-ext2.js' write`（20 项）、`write-faults`（8 项）与 `write-order`（14 项）需要本机 WSL Debian、root 运行权限、e2fsprogs（mke2fs/e2fsck/debugfs）、util-linux、acl/attr、Perl 基础解释器和 coreutils（含 sha256sum）。先对同一组加 `--list`。不自动安装软件或修改 WSL 配置；缺少环境即失败，不降为 PAVONIS 自读自写。

`tests/host/ext2/write/linux.js` 为已保存的验收脚本：仅用 mktemp 在 /root 创建私有工作目录，临时 drvfs 挂载本轮 Windows 输出文件夹，loop 只接脚本复制的普通镜像。正常往返用 ext2 驱动，默认 ACL/内嵌属性样本用 ext4 驱动及现有 128/512 字节 inode 样本；生产解析器再次验证特性集。保留生成脚本、getfacl/getfattr 和 fsck 记录。结束时卸载并清理 Linux 临时副本，Windows 本轮结果保留；不操作用户磁盘、Debian 系统分区或仓库原始样本。

正常镜像使用 e2fsck -fn，任何错误失败，不靠修复通过。stage/发布后旧引用两种中断单列修复前 -fn、-p 退出码和修复后 -fn，核对无关已提交字节。逐写/flush 故障专项验证后端隔离与资源交接，正常基线也做 fsck；不宣称它的每个错误镜像均经 Linux 修复。

先从本次启动镜像取得系统 UUID，排除同 UUID 的卷及所有 PAVO-SYSTEM 卷。仅当唯一的 PAVONIS 数据卷非清洁时，启动器使用 WSL Debian `/usr/sbin/e2fsck -p`；`PAVONIS_WSL_DISTRO` 可指定发行版。精确盘路径、分区偏移、检查退出码及前后日志保存在本轮 disk-check 目录。清洁盘无需工具；工具缺失或错误则阻止启动，不自动 -y。私有恢复入口为 `node "Source Code/tools/check-data.js" <已停止的精确镜像> <报告目录> <本轮 PAVONIS.img 或 system.ext2>`。开发默认使用 `Build Output/dev/data-ext2.img`，旧 data.img 保留且不自动迁移。
