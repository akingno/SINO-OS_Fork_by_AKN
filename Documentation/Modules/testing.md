# 测试框架与宿主工具

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

开发业务功能只查对应模块与选测指南。只有改注册表、虚拟机、报告或测试器本身时才沿框架追踪。

按[输出目录](../Development.md#build-output)存放报告。绑定镜像的专项用给定轮次，独立宿主专项可用 `tools/output.js` 的 `run(name)` 取得唯一目录。无构建归属的临时实验用 `scratch(name)`。目录与归档专项 `node "Source Code/tests/host/test-output.js" --list` 共 6 项，用本轮普通 SerialLog 构建目录替换 --list，摘要只读该次打印的 output-report.json。

## 阅读入口

相关文档按需查阅。[testing](../../Source%20Code/docs/testing.md)、[test-catalog](../../Source%20Code/docs/test-catalog.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`../regression.ps1`](../../regression.ps1)
- [`../test-summary.ps1`](../../test-summary.ps1)
- [`tools/dev-run.js`](../../Source%20Code/tools/dev-run.js)
- [`tools/vm-config.js`](../../Source%20Code/tools/vm-config.js)
- [`tools/qmp.js`](../../Source%20Code/tools/qmp.js)
- [`tests/support/regression-vm.js`](../../Source%20Code/tests/support/regression-vm.js)
- [`tests/support/specialty.js`](../../Source%20Code/tests/support/specialty.js)
- [`tests/support/regression-cases.json`](../../Source%20Code/tests/support/regression-cases.json)

## 并行开发

多名开发者同时修改时宜使用独立 worktree 隔离共享构建目录和源码指纹。相同工作目录内串行构建。

## 开发约束与补充说明

稳定业务用例在 tests/host/suites/，不互相调用；固定 ID 在 tests/support/regression-cases.json，组合仅放在 regression-suites.js / regression-catalog.js。新增独立专项用 tests/support/specialty.js 启动，不复制启动代码。统一入口保留 23 个功能组 / 94 个固定 ID（core 22 组 / 85 项，stress 1 组 / 9 项）。新增或修改入口时同步更新模块指南；全部数量和其他专项见 [当前测试目录](../../Source%20Code/docs/test-catalog.md)。

开发中临时测试放在 [tests/development/](../../Source%20Code/tests/development/README.md)，按模块/功能命名，在 [INDEX.md](../../Source%20Code/tests/development/INDEX.md) 登记命令、数量及启用/收尾条件。只在当前功能需要时运行，不默认加入稳定回归；功能完成必须决定提升稳定覆盖、合并重复、迁入压力专项或删除临时验证，并清理活动登记。

日常启动检查先执行 `-BuildOnly`，再把该次输出目录传给 `tests/host/test-boot.js`。独立系统专项显式接收本次构建目录。Windows LLVM-MinGW 和 QEMU 位于非默认目录时，设置 `PAVONIS_LLVM` 与 `PAVONIS_QEMU_DIR`，见 [环境说明](../../Source%20Code/docs/testing.md#环境要求)。

`node 'Source Code/verify-system.js'` 只运行 1 个宿主键盘逻辑检查，不需要 启动镜像；系统功能验收使用 regression.ps1。注册表变更运行 tests/host/test-regression-plan.js（12 项），报告选择变更运行 tests/host/test-report-summary.js --group selections（4 项）；路径相对 Source Code/。

Shell 宿主测试参数：`-ExpectedExitCode 1` 断言预期失败，`-TimeoutSeconds 5` 设置超时。报告在 `Build Output/dev/runs/shell-.../`。通道仅在 `-ShellBridge` 构建中启用。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| QEMU 测试基础设施 | tools/shell-test.js、tools/qmp.js、tests/support/regression-vm.js | 按改动选择；verify-system.js 仅宿主键盘检查 |
| VM 配置（RAM、CPU、QMP 身份） | tools/vm-config.js | `node 'Source Code/tests/host/test-vm-config.js'`；4 项，`--list` 预览 |

常用测试选择（仓库根目录，PowerShell）：

```powershell
.\regression.ps1 -Suite persistence   # 独立持久化检查，4 项
.\regression.ps1 -Suite core -Full    # 基础回归，仅显式手动全量运行
.\regression.ps1 -BuildOnly           # 仅准备 ShellBridge 镜像及符号，不执行测试
```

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
| 找接口 | `rg -n 'SYS_READ' 'Source Code/src32/task/process.cpp' 'Source Code/user/platform/include/sdk.h'` | 替换符号和文件 |

Windows 模型统一调用 tools/host-tools.js 的 hostCompile。使用 x86_64 UCRT 和静态 libc++，编译 i386 布局对象时不传链接参数。独立模型与统一入口按[选测指南](../../Source%20Code/tests/TESTING.md)验证。
