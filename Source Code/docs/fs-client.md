# 工作区文件客户端

`user/platform/include/fs_client.h`提供工作区相对路径、目录v2迭代、补全和原子行替换，底层使用同一file_v2::Client，不包含旧节点索引、命令解释器或环境能力。目录格式和文件协议见 [vfs-core.md](vfs-core.md)。普通Shell使用自身现行入口；本助手的调用方显式提供根句柄、内存和传输。

## 设计依据与边界

生产 pvsh 调用 Chdir 和 GetCwd，成功后用 sync_cwd 更新补全和上一目录缓存。内核持有真实的目录链，用户态拼写只用于显示、补全和已有 gcmd 参数处理。独立客户端的 change_directory 与 back 仍按显式根句柄工作，不会改变进程 cwd。

参考 [GNU Readline complete.c](https://gnu.googlesource.com/binutils-gdb/+/master/readline/readline/complete.c) 的全部匹配共同前缀、文件名引用及目录斜杠处理。这里不复制其实现或引入逐候选分配：只缓存有界候选、流式计算全部匹配前缀，显示使用独立转义文本。默认缓存 128 项不是目录或匹配总量上限。

名称255、路径缓冲4096（含NUL）、位置/身份u64沿用文件v2；交互行、argv和终端帧是独立容量，不可据此缩窄SDK。根句柄只借用现有授权；cwd不增加祖先句柄链，也不自动跟随其他进程的祖先改名，解析失败保持原状态。

## 助手契约

`join_path` 接受工作区根内的 cwd 和原始输入。输入开头 `/` 表示该授权根，根请求写为 `.`；Shell 将 `~` 展开成 `/home/user`，所有路径与补全都使用同一个授权根。相对输入只加分隔符，保留 `missing/../a`、`regular-file/../a`、重复斜杠和末尾斜杠，由内核分别报告 NotFound/NotDir 等错误。先检查全部长度，失败不写输出；输出缓冲不能与输入别名。

`Session.initialize(root, Memory, Policy)` 显式分配一次会话内存。Memory 使用调用者提供的分配/释放函数，返回正常堆对齐存储；initialize 的失败不建立半份会话。默认分配约 57 KiB：五份 4096 字节路径/行暂存区、4096 字节目录缓冲和 128 个完整名称候选；Session 自身另含小型结果状态。大缓冲不进入用户线程栈；release 显式归还一次存储，不关闭借用的根句柄。Session 不可复制、不支持并发或回调重入；回调/用户态取消应以正常返回错误结束操作，再 release，不能从回调直接销毁会话。

`change_directory` 和 `back` 临时从根打开目标目录，成功后更新 cwd/previous_cwd；失败保持二者不变。根保存为空字符串，cd 的成功同时使旧补全结果失效。只有根句柄持久保留，临时句柄在成功、解码错误、回调错误、扫描超限路径均显式关闭，不借助会阻塞的 RAII 析构。

`scan(client, path, visit, rights)` 复用 `directory_v2::Iterator`，整批校验通过后才将 `EntryView` 交给回调。视图和目录句柄只在当前回调内有效，不能保存视图指针。默认只申请 FS_ENUM，不逐项 stat/load；详细列表明确申请 FS_READ|FS_LOOKUP|FS_ENUM，并用 `stat_child` 对需要的项另开 FILE/stat/close。stat_child 失败不污染输出；任何显示转义都不改变 EntryView 中的原始名称。一次扫描的回调前缀可能已输出，最终状态仍必须向用户报告。

Policy 的默认/允许上限如下，扫描预算包括不匹配项。内核每页最多读取 64 KiB 目录数据，SDK 对 `Again` 最多自动重试两次。

| 资源 | 默认 | 可配置范围 | 超限行为 |
| --- | ---: | --- | --- |
| 目录缓冲字节 | 4096 | 32–65536 | 单条记录装不下时返回 S_LIMIT，不截断名称 |
| 缓存候选 | 128 | 0–256 | 继续扫描全部匹配，`matches/stored/more` 明确报告；0 为只计算前缀 |
| 已枚举记录 | 16384 | 1–65536 | S_LIMIT；本次补全结果不发布 |
| 成功页数 | 256 | 1–4096 | S_LIMIT，防止空推进页无限扫描；不按未扫描项猜测前缀 |

`complete` 跨页计算全部匹配的字节公共前缀，跳过 `.`/`..`，不隐含大小写/编码折叠。成功后 candidate(index) 返回会话缓存的原始名称；下次 complete/release/cd 后失效。缓存用尽仍返回完整 matches 和正确 common，`more=true` 的调用者必须提示“仅显示 stored/matches”，或用 scan 流式显示，不能宣称只存在前 128 项。扫描失败不更新调用者 Completion，旧缓存不可再取；重复 Tab 重扫但不重新分配。

`display_name` 将控制字节、高位字节和反斜杠显示为 `\xHH`；显示缓冲不足返回 S_LIMIT，原名不变。`apply_completion` 接受完整原始词跨度和原始目录前缀，用 `replace_word` 一次替换，保留词后的文本；空格、引号、反斜杠和 Shell 运算符用反斜杠引用。已知单一目录加 `/`，已知单一普通文件加空格，Unknown 不猜测类型或额外 stat。当前解析器不能忠实表达的控制字节/DEL 返回 S_NOTSUPPORTED，仍可显示并经 SDK 原名打开，不能把 `\xHH` 当作 Shell 输入编码。容量、内存准备或扫描错误保持编辑行、长度、光标和 cwd 不变，调用者不得先修改行再检查结果。

`copy_destination` 分别校验源路径、目标目录以及目标目录加源 basename 的总容量，不擅自删除源末尾斜杠。cp 另对两个实际打开且同时保活的 FILE 使用 `file_v2::same_file` 防止复制到自身，不以转义显示、截断路径或关闭后的整数身份比较。读写 offset/长度、Stat/Stage 观察 change 继续使用 u64；助手不负责命令调度或复制业务循环。


## 共享分页和只读树遍历（15.4）

`directory_v2::Reader::next` 复用 v2 的有界 Again 重试和整页校验。present 区分有效记录与正常结束，错误保留原状态码。零记录但位置前进时继续，末页先交付记录。position 只表示本目录中最后已交付记录的续读点。将页缓冲借给子目录前保存位置，返回时用原句柄和该 cookie 重置 Reader。调用者不计算 cookie。补全单独传入页数和条目预算，ls、find 和通配符没有候选缓存上限。

`directory_walk.h` 的 `walk::tree` 采用与 BSD fts 类似的前序、剪枝和后序事件。调用者提供 Workspace，文件系统负责位置，用户态决定顺序。find 在进程静态区放一个工作区，不逐层分配整页，不修改 cwd。每层保存长度、末分量位置、句柄、挂载和对象身份、change、续读点与失败状态。深度由 4096 字节路径内能容纳的分量数和剩余句柄共同约束。每个活跃祖先占一个句柄，复核另需一个临时句柄。起点和目录项都遵守授权根，不下降到 . 或 ..，UNKNOWN 打开后判型。祖先链中的相同活身份拒绝再次下降。

Enter 和 Leave 借用当前目录，Entry 借用父目录。路径、名字、借用的句柄均只在回调内使用。Enter 返回 Prune 触发 Pruned，回调返回 Stop 触发逆序 Cancel 并关闭活跃帧。遇到读取、打开或关闭错误报告 Error，允许继续独立的同级项，受影响子树不发正常 Leave，最终保留首错。稳定目录按后端顺序访问一次。目录并发变化期间仍遵循 v2 弱一致性，可能重复或遗漏。离开和恢复时从授权根复核路径与保活身份、版本。绑定变化或无法证明时报告不完整。句柄不足返回 S_LIMIT，不从旧路径重开后重放。

15.5 可以复用该接口做只读操作。目录项数字、关闭后的句柄、路径字符串和续读 cookie 均不能作为跨调用写入凭据。递归写入前须按 15.5 A2 在内核验证授权范围、父目录绑定和目标观察，并在同一次受保护操作中执行修改。保留借用句柄或先 stat 再 remove 均无法替代条件修改。

## 验证

稳定入口为 `node 'Source Code/tests/host/test-vfs.js' client`，先加--list；3项覆盖原始名称、补全及失败原子性。直接调用真实Client、codec、execute_request、OpenFile和VFS，以共享脚本后端与宿主地址映射隔离，并用freestanding i386编译全部Session调用。相关选择见 [专项说明](../tests/host/vfs/README.md)及[模块指南](../tests/TESTING.md)；宿主注入不代表真实页表OOM、磁盘格式或控制台键盘验收。
