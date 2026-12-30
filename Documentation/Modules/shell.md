# PavoShell 与命令工具

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先区分内建与独立命令。语法、选项和输出格式通常只需要用户态代码。

远程单次命令无法交互。直接调用 edit、fg、bg 或请求后台作业时，pvsh 向 stderr 写入提示并返回 2。

## 阅读入口

相关文档按需查阅。[user-shell](../../Source%20Code/docs/user-shell.md)、[shell-tools](../../Source%20Code/docs/shell-tools.md)、[shell-editing](../../Source%20Code/docs/shell-editing.md)、[job-control](../../Source%20Code/docs/job-control.md)、[config-files](../../Source%20Code/docs/config-files.md)、[file-tools](../../Source%20Code/docs/file-tools.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`user/pvsh.cpp`](../../Source%20Code/user/pvsh.cpp)
- [`user/pvsh_parse.h`](../../Source%20Code/user/pvsh_parse.h)
- [`user/shell_jobs.h`](../../Source%20Code/user/shell_jobs.h)
- [`user/shell_redirect.h`](../../Source%20Code/user/shell_redirect.h)
- [`user/shell_completion.h`](../../Source%20Code/user/shell_completion.h)
- [`user/gcmd.cpp`](../../Source%20Code/user/gcmd.cpp)
- [`user/file_commands.h`](../../Source%20Code/user/file_commands.h)
- [`user/stream_commands.h`](../../Source%20Code/user/stream_commands.h)

## 何时查看其他模块

端点语义转 [管道与标准流](streams.md)。前台和控制键转 [控制台、终端与键盘](terminal.md)。路径与权限变化转 [VFS 与文件接口](vfs.md)。

## 开发约束与补充说明

- pvsh 使用进程级 Chdir/GetCwd，fs_client 同步显示及补全缓存。进程只有一个授权根和当前目录。Shell 从 /home/user 启动，提示符显示 ~，普通程序用 CreateChild 继承根和 cwd。显式目录操作保留授权根边界。默认一次会话分配约57 KiB，目录缓冲4096、候选缓存128、扫描16384记录/256页；超候选预算继续计算全部匹配 common，并显式报告 more，扫描失败不修改行/cwd。单根目录 Shell 验收用 test-console.js --namespace（4 项，先 --list）。Shell 输入行最多 1023 字节，动态 argv 与 envp 合计 128 KiB（含两张指针表）；助手契约见docs/fs-client.md。

作业控制契约见Source Code/docs/job-control.md；TERM_PROCESSED=4，原始Ctrl+C为TERM_KEY/value3。pvsh 用 ContinueJob 放行、WaitJob 等整组清理，ConsoleWait 只监听设备、终端与根 Shell 完成；test-jobs.js5及按修改范围选择的组合，见TESTING.md。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| Shell | user/pvsh.cpp、pvsh_parse.h、gcmd.cpp | `regression.ps1 -Suite shell-waits`；契约 docs/user-shell.md |
| Shell 作业、列表和重定向 | user/shell_jobs.h、pvsh.cpp、shell_redirect.h、output.h | ShellBridge 下 test-jobs.js 5、test-shell-chain.js 5、test-shell-redirect.js 9，按模块选择，普通控制台 --jobs 4、--pipeline 5，先 --list |
| 常用命令与欢迎文本 | user/pvsh.cpp、gcmd.cpp、shell_commands.h、shell_banner.h | shell-commands（2 项，真实 pvsh/gcmd）；契约 docs/shell-tools.md |
| 用户配置与 Shell 配色 | user/config.h、shell_colors.h、shell_color_io.h、shell_highlight.h、pvsh.cpp | 新增 .conf 先读 [配置约定](../../Source%20Code/docs/config-files.md)。test-pvsh.js --colors 4，普通 test-console.js --colors 5，均先 --list |
