# PavoShell 与命令工具

作业编号预算跟随全局完成池（当前 64）。管道解析取消八段上限，实际准入逐段受进程、管道、完成记录、对象和句柄约束。查 shell_jobs.h 的组长 WAIT、通知和回滚。选测 test-job-events.js、test-shell-chain.js 以及普通控制台 --jobs、--pipeline，详见 TESTING.md。

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先区分内建与独立命令。语法、选项和输出格式通常只需要用户态代码。

远程单次命令无法交互。直接调用 edit、fg、bg、pavoshell 或请求后台作业时，pvsh 向 stderr 写入提示并返回 2。

`pavofetch` 由 gcmd 执行。查 shell_banner.h 的共享字形、cpu_name.h 的 CPUID 降级、pavofetch.h 的布局及 gcmd.cpp 的快照格式化。shell_jobs.h 仅给该工具传入 PVSH_DISPLAY（彩色会话标志、背景和前景 VGA 索引）。只有本地彩色会话且 stdout 为终端时生成 SGR。无参数独立前台调用且标准输出仍指向本地控制台时，shell_jobs.h 在交接前调用 clear_display()。验收见选测指南 pavofetch 组合。

无参数内建 `pavoshell` 在当前会话清屏并重显欢迎画面。修改时查 `pvsh.cpp` 的 welcome、clear_display 和 prompt，配色入口见 shell_config.h。首次进入保留磁盘提示。按[选测指南](../../Source%20Code/tests/TESTING.md)的清屏与欢迎画面组合验收，含普通控制台 --colors、--lists、--fallback 和远程 --case=commands。

## 目录遍历与展开

`user/platform/include/directory_v2.h` 的 Reader 供 ls、补全、find 和文件名展开共用。`directory_walk.h` 提供只读深度优先遍历，`name_match.h` 负责单分量匹配。命令入口见 `user/commands/find_args.h` 和 `find.h`。Shell 通过 `pvsh_parse.h` 标记活动符，在 `shell_glob.h` 中按已选管道固定 argv 和重定向目标。原始行 1023 字节，展开后每个进程受 128 KiB 启动预算约束。选测查 TESTING.md 的 ls、补全、别名、test-shell-chain 和重定向组合。

## 阅读入口

相关文档按需查阅。[user-shell](../../Source%20Code/docs/user-shell.md)、[shell-tools](../../Source%20Code/docs/shell-tools.md)、[shell-editing](../../Source%20Code/docs/shell-editing.md)、[job-control](../../Source%20Code/docs/job-control.md)、[config-files](../../Source%20Code/docs/config-files.md)、[file-tools](../../Source%20Code/docs/file-tools.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`user/shell/pvsh.cpp`](../../Source%20Code/user/shell/pvsh.cpp)
- [`user/shell/pvsh_parse.h`](../../Source%20Code/user/shell/pvsh_parse.h)
- [`user/shell/shell_jobs.h`](../../Source%20Code/user/shell/shell_jobs.h)
- [`user/shell/shell_redirect.h`](../../Source%20Code/user/shell/shell_redirect.h)
- [`user/shell/shell_completion.h`](../../Source%20Code/user/shell/shell_completion.h)
- [`user/commands/gcmd.cpp`](../../Source%20Code/user/commands/gcmd.cpp)
- [`user/commands/file_commands.h`](../../Source%20Code/user/commands/file_commands.h)
- [`user/commands/stream_commands.h`](../../Source%20Code/user/commands/stream_commands.h)

## 何时查看其他模块

端点语义转 [管道与标准流](streams.md)。前台和控制键转 [控制台、终端与键盘](terminal.md)。路径与权限变化转 [VFS 与文件接口](vfs.md)。

## 开发约束与补充说明

- pvsh 使用进程级 Chdir/GetCwd，fs_client 同步显示及补全缓存。进程只有一个授权根和当前目录。Shell 从 /home/user 启动，提示符显示 ~，普通程序用 CreateChild 继承根和 cwd。显式目录操作保留授权根边界。默认一次会话分配约57 KiB，目录缓冲4096、候选缓存128、扫描16384记录/256页；超候选预算继续计算全部匹配 common，并显式报告 more，扫描失败不修改行/cwd。单根目录 Shell 验收用 test-console.js --namespace（4 项，先 --list）。Shell 输入行最多 1023 字节，动态 argv 与 envp 合计 128 KiB（含两张指针表）；助手契约见docs/fs-client.md。

作业控制契约见Source Code/docs/job-control.md；TERM_PROCESSED=4，原始Ctrl+C为TERM_KEY/value3。pvsh 用 ContinueJob 放行、WaitJob 等整组清理，ConsoleWait 只监听设备、终端与根 Shell 完成；test-jobs.js5及按修改范围选择的组合，见TESTING.md。

ShellBridge 的 SlotProbe 只在命令链测试中按 QuerySystemInfo 填表。chain-handles.json 分开记录 before、peak、capacity 和 probeIssues。测量会消耗签发次数，不在普通会话采样。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| Shell | user/shell/pvsh.cpp、pvsh_parse.h、gcmd.cpp | `regression.ps1 -Suite shell-waits`；契约 docs/user-shell.md |
| Shell 作业、列表和重定向 | user/shell/shell_jobs.h、pvsh.cpp、shell_redirect.h、output.h | ShellBridge 下 test-jobs.js 5、test-shell-chain.js 5、test-shell-redirect.js 9，按模块选择，普通控制台 --jobs 4、--pipeline 5，先 --list |
| 常用命令与欢迎文本 | user/shell/pvsh.cpp、gcmd.cpp、shell_commands.h、shell_banner.h | shell-commands（2 项，真实 pvsh/gcmd）；契约 docs/shell-tools.md |
| 用户配置、配色与别名 | user/platform/include/config.h、shell_config.h、shell_colors.h、shell_aliases.h、shell_alias_load.h、shell_highlight.h、pvsh.cpp | 新增 .conf 先读 [配置约定](../../Source%20Code/docs/config-files.md)。配置管理、别名展开与命令分派联动时按选测指南“配置与别名”组合预览。仅配色选 test-pvsh.js --colors 4 和普通 test-console.js --colors 5 |

15.5 只读遍历见 du.h、list_directory.h 和 stream_commands.h，递归修改见 recursive.h、path_args.h 和 SDK conditional_file.h。日用命令见 daily.h、pvsh.cpp，历史见 shell_history.h、shell_jobs.h。按 TESTING.md 的递归命令及日用工具组合选测。

命令与装卷应用的跨重启检查使用普通构建 `test-console.js --persistence` 3 项，先 --list。覆盖 hello 的成功状态、find、通配符、管道、短路和重定向读回。歧义目标检查归入 test-shell-chain.js 的 lists。
