# 用户态平台边界

路径相对 Source Code。应用从 [hello](../apps/hello.cpp) 开始，用 [应用开发指南](app-dev-guide.md) 的工具独立构建。以下记录开发线现状，尚未冻结 SDK。

## 谁拥有这些文件

| 原先在 user/ 下的内容 | 现在的位置 | 使用范围 |
| --- | --- | --- |
| sdk.h、文件与目录 v2、replacement、fs_client、stream、output、terminal_sdk、时间、文本、配置、进程与统计头 | [platform/include](../user/platform/include/) | 用头文件名包含。纯头文件组件直接编入调用进程 |
| runtime.cpp、heap.h、elf/ | [platform/runtime](../user/platform/runtime/) | 工具链接入口、静态运行库、Note 与链接脚本。应用通过 SDK 使用堆和线程入口 |
| cpu_name.h、elf_symbols.h | [platform/lib](../user/platform/lib/) | pavofetch 的处理器名称与 pvsh 的符号解析，系统内部使用 |
| console_host.cpp、终端模型、视图、控制和远程适配 | [platform/services/conhost](../user/platform/services/conhost/) | conhost 专用。原 sdk.h 中的设备封装移到 device.h，权限审计和控制台测试可显式引用 |
| pvsh.cpp、解析、作业、别名、配色、补全与重定向 | [shell](../user/shell/) | pvsh 自有状态，普通与 ShellBridge 使用同一源码 |
| gcmd.cpp、命令表、过滤器、参数和诊断 | [commands](../user/commands/) | gcmd 实现与系统命令共用规则。pvsh、[edit](../user/editor/) 可以引用命令头，这些头不随独立 SDK 提供 |

## 调用与失败路径

| 正式调用者与入口 | 输入、结果与所有者 | 限制、并发与失败 | 验证与后续 |
| --- | --- | --- | --- |
| hello → StartupVector、StreamWriteAll | 入口交给进程启动向量。借用 out 写字节，返回 0 或 1 | 启动向量无效或写失败返回 1。短写由公共封装推进，端点寿命由进程和内核管理 | XQTB 检查构建，普通控制台 --persistence 验证装卷 hello 的输出和成功状态 |
| gcmd → file_v2、directory_v2、fs_client | 参数解析留在命令内。按授权路径打开，消费实际返回长度并关闭自有句柄 | 内核限制对象、槽位和每次请求大小。区分 EOF 与负错误，目录发生变化时按接口处理失效 | shell-commands。15.2 核算容量，15.4 统一遍历，15.5 接入命令 |
| pvsh、gcmd → stream、output | Shell 绑定启动流并释放临时端点，命令借用标准流，诊断写 err | 管道容量与对端存活决定可写性。短传输、等待、对端早退及启动失败必须能结束并回收 | console --pipeline。15.3 核算多段作业，15.8 验证并发 |
| edit → terminal_sdk、replacement | 用 in/out 进入前台，处理事件、绘制并保存。文档与撤销归 edit | 进入失败直接报错。进入后读文件失败也关闭已开文件并 leave，保留首个错误。前台和设备权由内核检查 | console --edit。15.6 解开固定尺寸，15.7 验证显示后端 |
| conhost → device.h | 受信进程读键、等待并按区域提交文字单元，远程构建另含受控适配 | 只有设备持有者能绑定布局并提交区域，VGA 和 VBE 由内核选择。知道系统调用号不能获得权限，客户端走会话接口 | policy、boot.remote.commands。Stage 16 的监督和日志需独立定义权限 |

应用通过公开封装进入系统调用。内联封装依赖共享 ABI，目录隔离只约束源码依赖。版本化查询的前缀兼容仍由 policy 覆盖。设备拒绝测试、ShellBridge 和私盘替换夹具都不构成面向应用的兼容承诺。

## 构建和装卷

1. [独立构建器](../tools/build-xqtb.js) 从 apps/ 发现单文件或目录应用。单独选择应用时只暂存目标源码、公开头、runtime、构建工具和所需的 src32 声明。api.h、types.h、terminal_cells.h、calendar_day.h 供目标头使用，task/xqtb.h 供宿主格式校验使用。保持相对布局，不复制 ABI 常量。新增依赖须复查独立清单。
2. [构建脚本](../tools/xqtb/build.sh) 对独立和批量目标使用同一套 Clang C++17、NASM、LLD 与静态 ELF32 入口。入口、运行库和应用对象链接成调试文件及交付文件。系统单目标附加输入见下表。批量和测试探针仍会暂存私有源码，无法单凭批量结果证明独立输入完整。
3. [注册表](../tools/user-programs.js) 的 system 让普通和远程系统卷包含 conhost、pvsh、gcmd、edit。fixtures 的 rootqa、shlaudit、conaudit、screenqa、outaudit、schedload 只供测试替换。bridge 的 brokerqa、termtest、pipetest、fstest、heaptest、reclaim、clitest、comptest、poltest、probe、spin、imageprobe 和开发项仅在 ShellBridge 装卷。bundled 显式选择 /apps 的随附目标。hello-fixture 与 apps/hello.cpp 分开。名称长度受进程名字段和扩展名约束，独立编译不会自动安装程序。[选择 SDK 与独立应用](app-dev-guide.md#选择-sdk-与独立应用)说明源码快照和清单。
4. 独立构建仍从当前工作树取 SDK，无法据此声明旧目标可复现。工具和参数见构建目录的 versions.txt 和 flags.txt，头与运行库身份见 inputs.sha256。Stage 16 用 svc 验证客户端与服务协议，Stage 17 再验证固定系统上的独立部署和回退。

## 系统程序单目标构建

下表列出公开输入之外暂存的实现与声明。命令头均来自 user/commands，内部辅助头来自 user/platform/lib。单目标和批量产物由 test-xqtb.js 的 reproducible 逐个核对 SHA-256。添加私有依赖时修改 tools/build-xqtb.js 的 privateInputs，不要把私有目录加到公共头搜索路径。

| 目标 | 附加输入 | 运行边界 |
| --- | --- | --- |
| hello | apps/hello.cpp | 标准输出，可独立编译 |
| pvsh、pvsh-bridge | user/shell、elf_symbols.h、src32/product-version.h、命令头 shell_text、shell_echo、filter_args、ls_options、find_args、du_args、path_args、shell_banner、shell_commands、integer | 配套命令表与会话。bridge 仅用于测试 |
| gcmd | user/commands 下的 gcmd.cpp 和命令头、cpu_name.h、src32/product-version.h | 命令分派与 pvsh 共用参数约定，不获得设备权限 |
| edit | user/editor、shell_commands.h | 当前前台会话及 TerminalInfo v2 |
| conhost | user/platform/services/conhost、src32/keyboard.h、src32/remote_wire.h | 受信启动路径与内核同版，远程构建另启用 PAVONIS_REMOTE |

Pavonis Note ABI 1 标识映像装载契约。旧客户端用 32 字节 TerminalInfo 查询时会收到 S_INVALID，新结构为 36 字节。设备操作 1（旧 VGA 整帧）已退役。独立编译不授予设备能力，也没有提供目标机安装或替换机制。

## 服务调用者需要的契约

| 调用者 | 现有依据 | 后续责任 |
| --- | --- | --- |
| 监督者 | [作业生命周期](job-control.md)中组长退出后整组仍占完成记录。组长 WAIT 持有到收尾，最后一级状态与全组完成分开。根 Shell 退出时清理普通作业。 | Stage 16 建独立实例所有者，启动前核授权，失败撤销端点和 WAIT。对异常退出设退避、频率预算及停止条件。 |
| svc 和客户端 | StartupVector 借用 in/out/err。用 StreamWriteAll 处理短写，错误走 err，命令返回退出码。pvsh 从 shell_commands.h 取帮助和命令名，补全另处理参数与路径。 | Stage 16 设计消息身份、委派、请求标识、超时后查状态和服务重启恢复。不可用 PID 或 Shell 作业号代替授权。 |
| 事件循环 | TERM_WAIT_JOBS 面向会话输入和作业变化，WaitJob 取一次性结果，管道按端点阻塞，线程可按 tick 休眠。S_AGAIN 允许重试，S_NOTFOUND 表示没有可观察作业，S_CLOSED 需处理对端关闭。 | Stage 16 统一多来源登记、单调期限、取消、公平性、关闭与重复通知竞态。先测就绪事件与超时同刻到达。 |
| 日志接收者 | 标准流由创建者绑定。慢消费者会阻塞写入。文件可读、名称发布、提交完成有各自的结果。 | Stage 16 分内核、平台、应用三域授权和留存，明确接收端故障、队列满、轮转和磁盘提交策略。 |

[编号寿命](identifier-lifetime.md)和可用并发量应分别核算。当前进程、完成记录各 64，线程全局 1024、每进程 64，句柄每进程 255，全局对象 1024。Shell 的 64 个作业号还受全局池可用量约束。单槽 PID、TID、对象和句柄签发预算分别为 16777215、1048575、4294967295 和 8388607（末句柄槽少一次）。句柄计数跨表。监督者应记录每次重启的签发量、各槽余量和失败路径消耗，不能用关掉的句柄数量推算剩余寿命。S_LIMIT 与 S_NOMEM 需要不同诊断。

用户态继续使用 Clang i386 freestanding C++17 和静态运行库。Stage 16 的内核编译器迁移应另存其布局对照，基础库只进入用户态，保持公开头不依赖服务实现。Stage 17 验证固定系统上的授权安装、更新与回退。独立交付前仍需核验系统身份、SDK 输入、制品摘要和授予的能力。
