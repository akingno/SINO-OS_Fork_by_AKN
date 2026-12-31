# 控制台、终端与键盘

会话和活跃组按需分配，入口为 terminal.cpp 的 create、reserveJob、processFinished 和 unref。keyboard.h 的 KeyboardQueue 存放 512 个已解码按键，conhost 用 TERM_FEED_INPUT（25）按代次投递并在背压时等待。当前本地 PROCESSED 作业阻塞时，KeyboardQueue::jobKey 让 Ctrl+Z 和未接管的 Ctrl+C 仍可中断。扫描只覆盖已入队的按键，验证用键盘宿主与 test-console.js --sdk。测试覆盖见 tests/TESTING.md 的键盘、terminal、terminal-waits 与交互组合。

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

按物理按键、终端事件和前台应用三段定位。显示错误先区分逻辑单元、重绘和 VGA 输出。

Shell 清屏和欢迎画面见 [PavoShell](shell.md)。clear_display 重置滚动历史，Ctrl+L 保留输入。全屏应用使用 Screen.clear()，需要光标归位时再调用 move(0,0)。

SGR 100–107 亮背景经 terminal_control.h、console_view.h 和 src32/console.cpp 输出。VGA 属性位 7 表示背景亮度。编辑帧和 colors.conf 的背景仍限 0–7。修改亮背景时按选测指南的 pavofetch 组合检查终端模型和实际显存。

15.7 经 SYS_CONSOLE View 查询实际行列。普通镜像默认优先 VBE 1280×800，开机加载时按住 Shift 强制 VGA。src32/framebuffer.h 负责位域、映射预算与逐格更新，console.cpp 负责后端选择和独立故障画面。检查标准 VGA 像素路径用 test-boot.js 普通 1 项。依赖文字内存的旧专项统一使用 Cirrus 回退。详见[显示交接](../../Source%20Code/docs/framebuffer.md)。

## 阅读入口

相关文档按需查阅。[text-console](../../Source%20Code/docs/text-console.md)、[terminal-sessions](../../Source%20Code/docs/terminal-sessions.md)、[terminal-sdk](../../Source%20Code/docs/terminal-sdk.md)、[interactive-runs](../../Source%20Code/docs/interactive-runs.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/keyboard.cpp`](../../Source%20Code/src32/keyboard.cpp)
- [`src32/console.cpp`](../../Source%20Code/src32/console.cpp)
- [`src32/terminal.cpp`](../../Source%20Code/src32/terminal.cpp)
- [`user/platform/services/conhost/console_host.cpp`](../../Source%20Code/user/platform/services/conhost/console_host.cpp)
- [`user/platform/include/terminal_sdk.h`](../../Source%20Code/user/platform/include/terminal_sdk.h)
- [`user/platform/services/conhost/terminal_model.h`](../../Source%20Code/user/platform/services/conhost/terminal_model.h)

## 何时查看其他模块

命令行编辑转 [PavoShell 与命令工具](shell.md)。全屏应用转 [全屏编辑器](editor.md)。进程组和阻塞唤醒转 [进程、线程与调度](task.md)。

## 开发约束与补充说明

前台组收尾期间重复取消不结束 conhost。全屏应用使用 pavonis::terminal::Screen，TERM_FOREGROUND_INFO/MODE=23/24，按 input_epoch 校验，ORDERED 只与 PROCESSED 联用，可加 CAPTURE=16 接管 Ctrl+C/D，队列 64 项，fg 后收到 Key::Resume 并由应用重绘。conhost 用 TERM_DISPLAY 在排完旧输出后处理 S_CHANGED 交接标记。绘制由 conhost 提交 8 字节逻辑格，内核负责 VGA 转换，应用不访问设备。

15.6 的 TerminalInfo v2 为 36 字节。布局代次 layout 独立于 input_epoch。TERM_FEED_INPUT 发送 RESIZE 时 bytes 为预期布局。模型按列宽分配两个 128 行环，协议上限 240×100。调整时同步检查 terminal_cells.h、terminal_model.h、编辑器和单页提交预算。SYS_CONSOLE 的 View、Bind、Region 见 text-console.md，校验入口为 task/process.cpp 和 console_region.h。选测见 TESTING.md 的 15.6 组合。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 开机文字 Shell | user/platform/services/conhost/console_host.cpp、src32/console.cpp、task/process.cpp:SYS_CONSOLE、loader.asm | `node 'Source Code/tests/host/test-console.js' <普通 BuildOnly 目录>`；9 项，含阻塞空闲与键盘唤醒；追加 `--persistence` 为 3 项跨重启自动保存检查；契约 docs/text-console.md |
| 文本会话后端 | src32/terminal.cpp/.h、task/process.cpp:SYS_TERMINAL；tests/guest/terminal_tests.cpp | `regression.ps1 -Suite terminal`；契约 docs/terminal-sessions.md |
| 终端阻塞读写与组合输入等待 | src32/terminal.cpp:wakeWaiter、task/process.cpp:SYS_TERMINAL / SYS_STREAM_WRITE / waitCondition；user/platform/include/sdk.h:TerminalWaitInput | `.\regression.ps1 -Suite terminal-waits`（11 项）；Shell 和 SDK 调用变化按 TESTING.md 追加；契约 docs/terminal-sessions.md |
| 根 Shell 直接创建 | src32/api.h、task/process.cpp、terminal.cpp；tests/guest/interactive_tests.cpp | `regression.ps1 -Suite interactive`；契约 docs/interactive-runs.md |
| 前台终端 SDK | user/platform/include/terminal_sdk.h、output.h、src32/terminal.cpp；docs/terminal-sdk.md | terminal 1，普通 test-console.js --sdk 7（先 --list --sdk），等待及前台改动按 TESTING.md 追加 |
| 行编辑与文本模型 | user/shell/pvsh.cpp、line_edit.h、terminal_edit_model.h、terminal_model.h | tests/host/test-line-edit.cpp / test-line-model.cpp / test-terminal-model.cpp；契约 docs/shell-editing.md |
| 键盘解码 | src32/keyboard.cpp | tests/host/test-keyboard.js（宿主逻辑） |

## CLI 并发测量

普通构建使用 `node "Source Code/tests/host/test-console.js" --read-vga --list` 或 `--read-vbe --list`，分别 7 和 6 项。双进程文件身份只在 VGA 组验证。将 --list 换为本轮普通构建目录，依次运行。私有 conaudit 在 Ctrl+Y 后计时，outaudit 生成负载。只采集来宾事件，不读取像素显存。[测量口径和摘要](../../Source%20Code/docs/read-performance.md)。

Remote 变体在安装待确认期间由受信 conhost 拦截物理 Ctrl+G。核对 user/platform/services/conhost/install.inc 的独立画面、旧键清空和 Ctrl+Y 批准，Esc 拒绝。Ctrl+C 关闭确认页后按原输入代次转交前台，保留安装请求。其他键不作决定。退出后重绘原终端。传输和提交由工作线程执行。选 test-boot.js --remote 的 install、cancel-install 两项。
