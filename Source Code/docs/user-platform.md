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
| hello → StartupVector、StreamWriteAll | 入口交给进程启动向量。借用 out 写字节，返回 0 或 1 | 启动向量无效或写失败返回 1。短写由公共封装推进，端点寿命由进程和内核管理 | XQTB 检查构建，15.9 再核对独立运行与旧二进制 |
| gcmd → file_v2、directory_v2、fs_client | 参数解析留在命令内。按授权路径打开，消费实际返回长度并关闭自有句柄 | 内核限制对象、槽位和每次请求大小。区分 EOF 与负错误，目录发生变化时按接口处理失效 | shell-commands。15.2 核算容量，15.4 统一遍历，15.5 接入命令 |
| pvsh、gcmd → stream、output | Shell 绑定启动流并释放临时端点，命令借用标准流，诊断写 err | 管道容量与对端存活决定可写性。短传输、等待、对端早退及启动失败必须能结束并回收 | console --pipeline。15.3 核算多段作业，15.8 验证并发 |
| edit → terminal_sdk、replacement | 用 in/out 进入前台，处理事件、绘制并保存。文档与撤销归 edit | 进入失败直接报错。进入后读文件失败也关闭已开文件并 leave，保留首个错误。前台和设备权由内核检查 | console --edit。15.6 解开固定尺寸，15.7 验证显示后端 |
| conhost → device.h | 受信进程读键、等待和提交 VGA 帧，远程构建另含受控适配 | 现有 80×25 帧仅由设备持有者提交。知道系统调用号不能获得权限，客户端走会话接口 | policy、boot.remote.commands。Stage 16 的监督和日志需独立定义权限 |

应用通过公开封装进入系统调用。内联封装依赖共享 ABI，目录隔离只约束源码依赖。版本化查询的前缀兼容仍由 policy 覆盖。设备拒绝测试、ShellBridge 和私盘替换夹具都不构成面向应用的兼容承诺。

## 构建和装卷

1. [独立构建器](../tools/build-xqtb.js) 从 apps/ 发现单文件或目录应用。单独选择应用时只暂存目标源码、公开头、runtime、构建工具和所需的 src32 声明。api.h、types.h、calendar_day.h 供目标头使用，task/xqtb.h 供宿主格式校验使用。保持相对布局，不复制 ABI 常量。新增依赖须复查独立清单。
2. [构建脚本](../tools/xqtb/build.sh) 对独立和批量目标使用同一套 Clang C++17、NASM、LLD 与静态 ELF32 入口。入口、运行库和应用对象链接成调试文件及交付文件。批量与内置目标仍需系统私有源码，批量通过不能证明独立输入完整。
3. [注册表](../tools/user-programs.js) 的 system 让普通和远程系统卷包含 conhost、pvsh、gcmd、edit。fixtures 的 rootqa、shlaudit、conaudit、screenqa、outaudit、schedload 只供测试替换。bridge 的 brokerqa、termtest、pipetest、fstest、heaptest、reclaim、clitest、comptest、poltest、probe、spin、imageprobe 和开发项仅在 ShellBridge 装卷。hello-fixture 与 apps/hello.cpp 分开。名称长度受进程名字段和扩展名约束，独立编译不会自动安装程序。
4. 独立构建仍从当前工作树取 SDK，无法据此声明旧目标可复现。15.9 记录工具、头文件、运行库及系统身份。Stage 16 用 svc 验证客户端与服务协议，Stage 17 再验证固定系统上的独立部署和回退。
