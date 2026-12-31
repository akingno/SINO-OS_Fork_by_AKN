# 用户态应用开发指南

应用直接包含 `sdk.h`，按需包含 `stream.h`、`file_v2.h` 或 `terminal_sdk.h`。见[用户态平台边界](user-platform.md)了解独立构建所需材料和受限接口。

用户态应用是独立运行在 Ring 3 的程序，包括 Shell、控制台宿主、文件工具等，并非 Shell 的专用名称。

## Pavonis ELF 构建

从仓库根目录运行以下任一命令。独立构建只生成文件。正式构建会从源码重新编译，直接把 ELF 文件打包到系统盘。

```powershell
node 'Source Code/tools/build-xqtb.js' hello
node 'Source Code/tools/build-xqtb.js' pvsh
node 'Source Code/tools/build-xqtb.js' gcmd
node 'Source Code/tools/build-xqtb.js' edit
node 'Source Code/tools/build-xqtb.js' --all
```

独立应用只引入公开 SDK 和自身代码。系统程序单独构建时还有[各自的私有输入](user-platform.md#系统程序单目标构建)。构建不会更新运行中的系统卷。

单程序输出为 `Build Output/dev/runs/xqtb-<编号>/apps/hello/hello.xqtb`，批量输出在独立轮次的 `apps/all/`。取本次命令打印的目标目录，后续构建不会覆盖上一轮。个人文件请另存。检查文件时直接用 llvm-readelf、llvm-nm 或 GDB 打开 .xqtb。完整 DWARF 在同名 .debug 中，另有链接映射、段摘要和 llvm-readelf 报告。manifest.json 记录输入清单摘要、源文件和交付文件 SHA256，inputs.sha256、flags.txt、versions.txt 保存具体输入、编译参数与工具版本。

Windows 端需要 Node、tar.exe 和 WSL 中名为 Debian 的发行版。Debian 端需要 bash、tar、Clang/LLD、libc++-19-dev, libc++abi-19-dev, libclang-rt-19-dev, libunwind-19-dev、NASM、LLVM 19，专项还使用 GDB。批量构建只调用一次 WSL，使用默认用户的临时目录，无需盘符映射或 root。原生 Linux 可用 Node 和相同 Debian 工具直接运行。宿主校验器使用本机 C++ 库，目标程序只使用项目 SDK。

- 在 `Source Code/apps/` 添加 `name.cpp` 或 `name/`，后者编译该目录第一层全部 .cpp，头文件可放在子目录。无需登记。名称限 1–26 个小写 ASCII 字母、数字、下划线或连字符，首字符为字母。拒绝系统程序、测试夹具和应用之间的重名，以及 Windows 设备名、entry、runtime 和 all。
- 参考 [hello.cpp](../apps/hello.cpp)。推荐 `extern "C" int main()`。同时支持已有的 C++ main 无参、argc/argv 或 argc/argv/envp 形式。入口调用 pavonis_startup，按现有启动向量传参，返回值交给 SYS_EXIT。工作线程沿用 SDK 的 pavonis_thread_start。pvsh-bridge 和 hello-fixture 分别是测试 Shell 变体和旧的 hello 探针。
- Clang 使用 i386 裸机目标、4 字节调用栈对齐、x87 和 4 KiB 栈探测。LLD 直接生成静态 ELF32。PT_NOTE 的 owner 是 Pavonis，type 和 ABI 均为 1。GDB 可能提示 .note.pavonis 位于 LOAD 外，因首个文件页仅供校验。调试符号和反汇编仍可使用。
- [共享校验器](../src32/task/xqtb.h) 仅读首个文件页，以完整文件长度检查段范围。RX 起始地址为 0x40000000，文件和内存长度相同。可选 RW 段允许纯 BSS。段地址与文件偏移都按 4096 对齐。符号表和节名由宿主另查，内核不依赖它们。缺少 Pavonis 声明、动态链接或不支持的程序头均拒绝。

## 选择 SDK 与独立应用

在仓库根目录用 PowerShell 导出当前 SDK，然后指定一个包含 `hello.cpp` 或 `hello/` 的源码目录。下面使用仓库示例，外部项目只需替换 `--apps` 的目录。

```powershell
$builder = 'Source Code/tools/build-xqtb.js'
$sdk = node $builder --export-sdk
node $builder hello --sdk $sdk --apps 'Source Code/apps' --requires streams
```

- `--export-sdk` 在独立轮次保存公开头、静态运行库源码、入口与链接脚本、共享声明和 sdk.json。用对应系统构建的清单核对 sdkSha256。仅使用可信 SDK，摘要只能检查一致性。
- `--sdk` 和 `--apps` 省略时使用工作树中的 SDK 和 apps。目录按名称选取，其他应用不会被编译。显式 `--all` 会编译整批发现的目标，适合开发检查。
- `--requires` 可重复。每项用小写字母开头，其余字符为小写字母、数字、点、下划线或连字符。该项声明额外平台能力，默认空列表。能力协商和授权在后续阶段实施。
- 单目标应用目录的 inputs/ 保存实际暂存的输入。manifest.json 的 files 项包含名称、i386、ELF32、校验器读取的 Note ABI、能力列表、源码与 SDK 摘要、字节数和内容 SHA256。buildId 是这些字段的确定性摘要，重复构建相同内容可得到同一身份。系统版本号不参与判断。调试文件、参数及源码留在宿主，16.1a 尚未提供安装命令。

## 打包与运行

在仓库根目录用 `powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly` 构建普通镜像，或用 `启动开发版.cmd` 构建并启动。内核由 WSL Debian 的 Clang 编译，Windows LLD 链接。用户程序统一经 tools/build-user.js 调用 WSL Debian，无需在客户机安装工具。

系统程序放在 /boot。仅 [注册表](../tools/user-programs.js) 的 bundled 项会装入 /apps，目前为 hello。普通独立应用不随系统编译、装卷，也不计入系统源码指纹。输入 hello、hello.xqtb 或 /apps/hello.xqtb 都可看到 Hello, Pavonis!。含斜杠的路径按原样查找。裸命令按 PATH 目录顺序查原名，无扩展名时在同一目录再试 .xqtb。数据卷禁止执行。

XQTB 是静态 i386 ELF32 ET_EXEC，使用 Pavonis 系统调用和启动向量。入口文件见 user/platform/runtime/elf/entry.asm，脚本见 user/platform/runtime/elf/linker.ld。标准 PT_NOTE 中 namesz=8，名称含结尾 NUL，descsz=4，描述为小端 ABI 版本。加载器只映射 PT_LOAD，按 p_filesz 复制并把末页剩余字节清零，整页 BSS 在首次访问时分配。程序必须装入 [0x40000000, 0x80000000)，实际容量受可用内存约束。旧格式或依赖已变更接口的程序须重编译。交付文件保留 .symtab 和 .strtab，Shell 仅在能确认故障函数时显示原始符号名。[崩溃报告与日志](crash-reports.md) 说明如何使用同一构建的调试文件定位源代码。

## ABI 限制

- 使用 freestanding C++17 ，支持 x87 浮点，无 SIMD、宿主 libc、异常或动态链接
- 64 个用户进程槽，另设内核进程槽；全局 1024 个线程槽，每进程最多 64 条线程记录
- 每进程最多 255 个本地句柄，全局 1024 个对象。通过 QuerySystemInfo 读取 max_handles 和 max_objects。新段分配失败返回 S_NOMEM，容量耗尽返回 S_LIMIT。见[编号寿命](identifier-lifetime.md)
- 用户主栈预留 1 MiB，初始只映射栈顶一页；工作栈默认 16 KiB，可选 4 KiB–1 MiB 并按需填页。两者下方均有 16 KiB 无映射保护区；工作栈由内核选址
- `pavonis::thread::create` 启动的线程可以直接返回退出码，或通过 `pavonis::thread::exit` 提交退出码
- 文件访问使用 File/Dir v2；读写先返回已确认字节数，零进展错误返回统一负数状态。旧整文件 Read/Write 已退役
- 目录句柄权限只能收缩，数据卷禁执行；系统卷只读，文件授权不允许访问内核内存

## 文字控制台

普通镜像由受信任的 `conhost.xqtb` 持有 SYS_CONSOLE 设备权限，按逻辑区域提交给 VBE 或 VGA 后端，设备前景和背景各支持 16 色，Screen.colors 的背景参数仍为 0–7。应用从 TerminalInfo v2 获取当前列数、行数和布局代次。全屏应用使用[终端 SDK](terminal-sdk.md)，自行选择颜色。
应用通过文本会话和标准流收发数据，不直接访问显存或键盘。Shift+PageUp/PageDown 由 conhost 处理，历史浏览时输入光标所在行固定在底部。

## 权限策略

### 兼容策略

按启动时授予的能力访问旧式全局接口，主要供兼容程序和探针使用。

### 严格策略（caps=0）

严格进程仅能调用白名单中的系统调用。Shell、文件工具和新用户程序运行在此策略下。

受保护只读 boot 节点的加载器在解析后移除所有能力位，不区分大小写或别名路径。

## 常用系统调用

### 查询

- `QuerySystemInfo(SystemInfo*)`：只读系统信息（48 字节），含 features 位
- `QueryStartInfo(StartInfo*)`：只读启动策略（24 字节）
- `Time(TimeOfDay*)`：缓存的本地 RTC 时间（12 字节，时/分/秒）
- `Calendar(CalendarTime*)`：完整日期时间（32 字节）

### 进程

- `CreateProcess(spec, &pid)`：凭映像目录执行权启动严格孩子，返回WAIT完成句柄及完整PID
- `GetProcessResult(handle, out)`：非阻塞查询进程结果（正常退出/故障/取消/外部终止）
- `ManageProcess(pid)`：父进程或会话管理者按完整PID取消活动进程
- `WaitProcess(handle, out, timeout)` / `WaitJob(handle, out, timeout)`：阻塞等待完成结果
- `ListProcesses`/`ProcessDetails`：按会话可见范围列举，父进程/会话管理者查看详情；旧自身组查询退役
- `QueryReclaimScore(out)` / `SetReclaimScore(priority)`：查询自身回收评分，或在 0–400 内调高；仅限持有能力位的兼容进程，严格进程返回 `S_DENIED`

### 线程与事件

- `pavonis::thread::create(entry, argument, flags)`：启动工作线程并返回 TID，默认可 join
- `pavonis::thread::join(tid, out, timeout)` / `query(tid, out)` / `detach(tid)` / `exit(code)`：阻塞或非阻塞领取结果、放弃结果、结束当前线程。`query` 成功也会消费结果
- `pavonis::event::create()` / `set(handle, signaled)` / `wait(handle, timeout)` / `query(handle)`：手动复位事件，`wait` 阻塞，`query` 立即返回
- 两个命名空间各有 `available()`，用于检查内核能力位

### 内存

- `malloc` / `calloc` / `realloc` / `free` / `malloc_size`：SDK 堆，16 字节对齐，分配与释放可跨线程
- `AnonMap(bytes)`：申请匿名映射，返回原始 `u32`，先用 `AnonMapStatus(result)` 判断，`S_OK` 时才作为地址使用
- `AnonUnmap(base)` / `AnonUnmapRange(base, bytes)`：解除整份分配或其中一段
- `pavonis::mprotect(base, bytes, protection)`：切换匿名页的只读和可写权限
- `AnonSetPurgeable(base, enabled)`：标记可在内存压力下丢弃的缓存。使用前先 `AnonLock(base)` 再 `AnonQuery(base)`，返回 `S_CHANGED` 时在锁内重建并重新标记，用完 `AnonUnlock(base)`

错误码、配额和并发约定见 [os-interface.md](os-interface.md#anonymous-memory)。

### 文件

严格进程使用显式目录授权。

- `GrantDirectory(path, rights)`：兼容启动者获取目录句柄
- 用 `OpenAtV2(dir, name, rights, flags)` 相对打开文件，用 `FileReadAtV2(file, offset, buf, len)` 和 `FileWriteAtV2(...)` 按位置读写。
- 用 `FileStream(file, mode)` 派生单向流。输入选 `STREAM_MODE_READ`，输出选 `STREAM_MODE_WRITE` 或 `STREAM_MODE_APPEND`。同一流的副本共享位置，关闭原文件句柄后流仍有效。需要持久化时显式提交所在卷。
- `FileStageV2`、`FilePublishV2` 和 `FileCommitV2` 用于暂存、发布和提交单文件。`DirectoryCommitV2` 提交目录所在卷

### 管道

- `PipeCreate(capacity, out)` 创建 1–65536 字节的管道，按实际容量回绕。Shell 默认使用 65536 字节，宿主 Run 通道使用 4096 字节。
- 单次写入至多 `min(4096, capacity)` 字节时保证不交错。空间不足或已有写者排队时非阻塞写返回 `S_AGAIN`，不会写入前缀。更大的写入仍允许短写。读取没有消息边界。
- 用 `QueryStreamInfo(handle, &info)` 查询流类型和方向。程序通过 `cli.in` 读取输入，向 `cli.out` 写数据，向 `cli.err` 写诊断。用 `if (StreamWriteAll(cli.out, buf, len) != S_OK) return 1;` 检查整段输出结果。
- `StreamReady(handle)`：查询就绪状态
- `StreamReadBlocking(handle, buf, len, timeout)` / `StreamWriteBlocking(...)`：阻塞读写管道端点或终端客户端

### 终端会话

- `SYS_TERMINAL`：控制端和程序端操作，支持行/raw 模式、回显、Ctrl+C 等
- `TerminalReadBlocking(handle, buf, len, timeout)` / `TerminalWaitInput(handle, timeout)`：阻塞读取字节，或等待字节与终端事件中的任意一个

以上阻塞调用的 `timeout` 以 tick 计，0 表示无限等待，最多 60000。

### 交互启动

原子绑定 CLI 参数、目录授权、定向标准流与会话。详见 [interactive-runs.md](interactive-runs.md)。

### 写工作区

- `SYS_WORKSPACE`：由内核启动的可信 conhost 取得单一根目录并委托给 Shell，Shell 按需收缩工具权限
- `SYS_DIRECTORY_COMMIT`：提交该目录所在的卷。写入数据盘后可用 CommitWorkspace 提交 /home/user 所在卷

### 行编辑

- `TERM_EDIT` 等 4 项 SYS_TERMINAL 操作（17–20）

## 用户态运行库

`user/platform/include/stream.h` 提供有截止时间的等待辅助函数：

- 用 `StreamWriteAll` 持续写出正常数据到 stdout，错误和用法提示写入 stderr。下游暂停时等待，不设置三秒期限。
- `StreamReadFor` / `StreamWriteFor` / `StreamWriteAllFor`：带超时的流操作
- `ProcessWaitFor`：按截止时间等待进程完成

流和完成等待在条件未就绪时挂起调用线程。`S_TIMEOUT` 不自动取消子进程。

## 示例应用

- [apps/hello.cpp](../apps/hello.cpp) 使用启动向量获取标准输出，运行时输入 `hello`。
- `user/platform/services/conhost/console_host.cpp`：受信任的文字控制台宿主
- `user/shell/pvsh.cpp`：严格 Ring 3 Shell
- `user/commands/file_commands.h`、`user/commands/gcmd.cpp`：读取和写入文件的工具

## 详细契约文档

- [os-interface.md](os-interface.md) — 系统调用接口
- [bounded-cli.md](bounded-cli.md) — 宿主管道 CLI
- [file-objects.md](file-objects.md) — 文件对象与目录授权
- [stream-pipes.md](stream-pipes.md) — 管道
- [terminal-sdk.md](terminal-sdk.md) — 前台终端应用与批量输出示例
- [terminal-sessions.md](terminal-sessions.md) — 文本会话后端
- [interactive-runs.md](interactive-runs.md) — 交互启动
- [user-shell.md](user-shell.md) — Shell 命令与契约
- [file-tools.md](file-tools.md) — 只读文件工具
- [shell-tools.md](shell-tools.md) — 日常命令
- [workspace-shell.md](workspace-shell.md) — 写工作区
- [shell-editing.md](shell-editing.md) — 行编辑
- [text-console.md](text-console.md) — 开机文字控制台
- [boot-image.md](boot-image.md) — 启动镜像布局

## Serial deployment on development targets

Use the exact remote build's `sdk` directory. It carries the SDK input digest, the runtime object from the system build, compiler flags, tool versions and linker script. The standalone builder still compiles the supplied runtime sources. Keep the returned directory with its manifest and symbols.

~~~powershell
$app = node 'Source Code/tools/build-xqtb.js' hello-dev --apps $sources --sdk "$build\sdk" --requires streams
.\hardware.ps1 -RunDirectory $run -Capabilities -Json
$id = [guid]::NewGuid().ToString('N')
.\hardware.ps1 -RunDirectory $run -Install $app -OperationId $id -Json
.\hardware.ps1 -RunDirectory $run -Inspect $id -Json
~~~

Here `$sources` contains hello-dev.cpp, `$build` identifies the remote image, and `$run` is the current serial capture. A trusted direct cable and physical confirmation are required. See [the operator guide](../../Documentation/Serial-Remote.md#应用安装). An installed app can run via `/installed/hello-dev.xqtb` and remains selected after a clean reboot of the same image. Run interactive programs on the target keyboard.

The protocol reports i386 ELF32, Note ABI 1, the current boot discriminator and a per-transfer capacity estimate. Features are streams, files-v2, terminal and threads. Requirements describe compatibility only. The system build ID, application build ID, SDK fingerprint and content hash are separate. Deployment protocol 2 supports -Candidate, -Versions, -SelectApp and -Uninstall. Read generation before updating and pass it with -ExpectedGeneration. The revision identifies an installed payload, while generation also advances on selection and removal. A lost reply calls for a receipt query before any retry.
