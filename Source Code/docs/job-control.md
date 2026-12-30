# 前台作业与终端输入

## 暂停、继续与任意等待（11.3 A）

提示符下，根 Shell 以 TERM_WAIT_JOBS 等待输入或作业变化。PollJob 使用 SYS_PROCESS_RESULT，EBX 为 0，EDX 为 RESULT_JOB_FLAG，与 WaitJob(0) 共用一次性报告。仍有作业但暂无变化返回 S_AGAIN，无可观察作业返回 S_NOTFOUND。前台运行期间 WaitJob(0) 也处理后台结果，完成即释放句柄并提交成功的写操作，终端消息等前台归还后显示。

每个会话只有一个前台组。组记录在创建组长时预留，发布后由会话链表持有，最后一个成员退出时摘除。每组至少占用一个全局完成记录，组长先退出也不能释放这份记录。分配元数据失败返回 S_NOMEM，进程、完成记录、对象或句柄用尽时可能先返回 S_LIMIT。

pvsh 每会话按 SESSION_JOB_LIMIT（跟随 PROCESS_COMPLETIONS，当前 64）保留稳定编号。已完成但尚未显示的通知仍占号，直到显示后才能复用。命令原文和单段程序回溯路径按长度分配。编号只在本 Shell 内查找，跨等待按完整组长 PID 归集。提高容量需同步核算完成池、进程槽、对象池、每进程句柄和用户态记录大小。

会话根 Shell 用 ContinueJob(group, PROCESS_FOREGROUND) 启动或恢复到前台，也可将正在运行的后台作业调入前台。flags 为 0 时只放行停放的作业，终端留给 Shell。查找使用完整组号，不依赖组长仍然存活。

解析容量由输入行、词法和阶段表决定。执行前检查外部段数与 SystemInfo.max_processes（含 Shell）、PROCESS_COMPLETIONS，以及连接数与 PIPE_COUNT。首段展示内建不占子进程。该检查只排除必然超限的命令，不预占资源。其他会话、未关闭的 WAIT、端点和等待回收的对象都会降低实际容量。建链失败不会撤销先前已执行的打开或截断。

管道从右向左创建。最后一级为组长，其余各级由根 Shell 用 job=组长 PID 加入，同样持有主终端客户端。加载期间禁止放行，加载后复查组状态。首次放行前有成员退出则禁止继续创建和放行。Shell 在失败时用 CancelJob 取消整组并等待收尾，成功时只保留组长 WAIT。作业状态取最后一级，整组退出后才发布。

Ctrl+Z 对应 TERM_KEY 26。提示符下忽略，原始模式交给程序。PROCESSED 开启时记录输入模式、暂停整组并立即归还前台。返回用户态前的停放边界见 [task 子系统](task-subsystem.md)。WaitJob 返回 PROCESS_STOPPED（7），detail 为 STOP_CTRL_Z。后台阻塞读、等待输入或修改模式触发 STOP_BACKGROUND_INPUT，原调用在前台继续，后台恢复后仍需输入会再次暂停。每次暂停最多报告一次，成功继续时清除未取走的暂停通知，整组结束优先。已使用 ORDERED 输入的作业恢复到前台时，内核先投递 TERM_RESUME 再唤醒输入等待。应用通过 [终端 SDK](terminal-sdk.md) 的 Key::Resume 重绘。

WaitJob(0, out, timeout) 和 WaitProcess(0, out, timeout) 分别选择调用者仍有 WAIT 权限的作业和子进程。每个进程有独立等待队列。按句柄表顺序选择，重复句柄共用结果消费标记。具体句柄的等待也消费对应变化，最终结果仍可按具体句柄重复读取。GetProcessResult 查询不消费。没有可等对象返回 S_NOTFOUND。等待期间关闭句柄会唤醒调用者重查。

## 管道绑定与退出保存（12.2 C）

每段先绑定默认管道，再按原文顺序更新三个标准流。多个角色共享的句柄在最后一个角色被覆盖或本段创建结束时关闭。父进程跨段只保留组长 WAIT 和下一段所需的写端。中途失败先关闭临时对象，取消已创建成员并等待整组完成，再处理已打开文件的修改。

### 15.3 联合测量

ShellBridge 构建 `regression-20261230-205913-cc24a136` 的 `test-shell-chain.js` 同时保留九个后台作业、九段首尾重定向链、独立的 remote-once 管道和第三个无显示会话。主 Shell 占用 6 个基础句柄与 9 个后台组长 WAIT。中段另有组长 WAIT、下游写端、新管道两端及临时成员 WAIT。实测峰值 20 / 255。通过复制既有目录测量空槽产生 4957 次临时签发，不能算作业务峰值。

| 采样点 | 本地 Shell 句柄 | 进程槽（其中退出中） | 完成记录 | 有引用对象 | 有端点的管道 | 系统空闲页 |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 已建八段 | 20 | 22（0） | 21 | 69 | 9 | 782602 |
| 九段放行 | 16 | 23（0） | 22 | 73 | 9 | 782579 |
| 首个成员发布退出 | 16 | 23（1） | 22 | 69 | 9 | 782461 |
| 末个成员发布退出 | 16 | 15（1） | 14 | 36 | 1 | 782928 |
| 提示符确认 | 15 | 14（0） | 13 | 35 | 1 | 782929 |

完整采样写入该轮 `chain-handles.json`。逐成员退出在发布完成记录期间采样，此刻仍有清理责任。除本地句柄外均为系统值。首个成员退出时相较提示符少 468 页（1872 KiB），含缓存和其他并发活动。所有会话退出并清理缓存后，空闲页回到 783566，挂载引用回到 16，有引用对象和对象引用均回到零。

实际进程池通常先于本地编号耗尽。仅在 ShellBridge 专项中以九个编号预算验证原作业不被覆盖。另以真实句柄只留四个空槽、真实管道只留两个名额，验证中途 S_LIMIT 后可重建。job-events 的 many 通过后台读停放事件对象持有者，验证全局对象池耗尽、活跃组耗尽和保留退出 WAIT 时的完成池耗尽及恢复。

Shell 打开的写目标与交给子程序的写权限分别记账。停止只记录状态，最终完成才提交。确认 exit 或 Ctrl+D 后先向所有组发 CancelJob，再用共享的 5000 tick 期限等待整组清理，合并提交可写工作卷。超时或取消失败保留未回收的作业和待提交状态。提交失败回到提示符，退出时可重试。监督者缺少上一会话全部写者已回收及存在待提交修改的联合证据，异常终止仍可能丢失未确认的修改。启动时不自动补交，也不尝试通过提交修复只读卷。

## 直接创建前台作业

根 Shell 可用 ProcessCreateSpec.job=PROCESS_NEW_JOB 预留一个作业。组长获得独立主客户端，标准流逐项显式选同一 Shell 的终端角色、管道或零。主线程发布到单独的停放队列，前台仍归 Shell。取消、挂断和内存回收沿正常终止路径移除停放线程。

ContinueJob(pid, PROCESS_FOREGROUND) 由根 Shell 调用，一次切前台并放行，重复放行不再入队。WaitProcess 观察组长本身，WaitJob(leader_wait, out, timeout) 报告暂停，或等最后成员发布并返回组长历史结果。非组长 WAIT 返回 S_INVALID。超时不改输出，最终结果可重复读取。作业持有组长完成对象和终端引用，提前关闭观察句柄不会取消作业。最后成员发布时自动归还前台并恢复 Shell 模式 0，未放行的作业结束不改变输入状态。

生产 pvsh 和无界面 pvsh 都使用上述路径。见[交互启动时序图](interactive-runs.md)。

## 身份与完成

交互命令通过SYS_PROCESS_CREATE的job字段各自建立新进程组，组号是组长的完整PID；根Shell单独一组。普通后代继承父进程的会话与组，父进程先退出的内核收养不改变组归属。终端以会话身份和完整组号判断前台，TerminalInfo.foreground表示组号；组长退出或PID槽被其他进程复用，不改变仍存活的作业身份。

每个作业拥有独立完成状态：组号、已发布成员数、组长结果。成功提交PID时计入成员，所有执行资源、内核调用栈及等待节点清理完毕、发布进程完成时才减去成员。创建失败不计入；计数操作只访问两个固定会话槽，不扫描全局线程。组长结果保留到整组结束，最后一个成员完成时唤醒整组等待者。结果仍取组长；不会把最后退出的后代结果覆盖上去。

ConsoleWait 只观察根 Shell 完成及终端与键盘事件。关闭最后一个控制句柄会结束整个会话。

## 流委派与唤醒

同组成员可通过ProcessCreateSpec显式传递自己持有的终端stdin/stdout/stderr角色，内核建立归属于孩子完整PID的Client；验证会话、组、方向，且不继承主终端客户端权限。部分角色可与管道混合，零角色不隐式绑定。需要原始模式的作业由持有主客户端的组长设置模式。

终端维护实际Client链表。输入和事件按前台组通知，输出空间释放通知所有可写成员；多个成员及同一对象的多个等待者都能重新检查条件。普通访问仍检查调用者PID、会话和组。后台成员可写，轮询输入返回 S_AGAIN，Ready 隐藏读就绪；终端流委派不会给后台组前台回收评分。关闭一个成员Client不使仍有成员的作业丢失前台。

## Ctrl+C与模式交接

Shell 持有前台时，原始事件队列中的 Ctrl+C 同时充当待处理中断。pvsh 在执行一行前后调用 `TakeShellInterrupt()`。`ContinueJob` 在放行和重置终端前也执行同一检查。检查只移除已排队的 Ctrl+C，保留其余事件的顺序。命中返回 `S_INTERRUPTED`（-27），前台和作业状态不变。新建管道回滚，fg/bg 保留原作业。提示符仍由编辑器消费按键。交接之后的输入由新前台组的模式解释。

处理模式下成功取消活动组会记录 `JOB_INPUT_CANCELED`。最后一个成员清理时将来源保存到作业完成记录。最终 WaitJob / PollJob 结果的 detail 高位置位，低位用 `PROCESS_DETAIL_MASK` 读取。即使组长先正常退出，pvsh 也据此设置状态 130。WaitProcess、GetProcessResult 和停止通知不带该位。管理取消、挂断、回滚及原始按键不会设置该位。

TERM_MODE位：LINE=1、ECHO=2、PROCESSED=4。默认模式为7；0为无回显原始输入。conhost如实上报TERM_KEY/value=3，由终端决定：

- PROCESSED开启：登记前台组全部成员的CANCELED/code=0终止请求。
- PROCESSED关闭：排入TERM_KEY/value=3，交给程序自行处理。TERM_CANCEL保留为控制端的同义输入路径，同样服从模式；没有Shell专用TERM_INTERRUPT分支。

pvsh编辑和创建作业时使用0；终端在交接给命令时恢复7。原始Ctrl+C清除当前行与草稿、记状态130并重绘。前台交接、作业完成和控制端关闭共用终端交接/重置逻辑，清理旧输入、编辑状态和事件；恢复Shell时直接恢复0，保留待排出的输出。组长完成而成员仍存活时，仅置PROCESSED位，保留LINE/ECHO，保证Ctrl+C仍能取消余下作业。规范行输入最多255个内容字节，另留1字节接收换行；多余内容丢弃，退格仍可用。

## 终止与回收

父进程/会话管理者管理权限见进程管理契约。输入取消只作用前台作业；会话结束作用全部会话成员；内存回收只连带同一作业组，不能因回收命令而连带Shell。作业有存活成员时，等待结果的Shell不参加受害者选择；空闲Shell仍按自身评分参与。正在等待内存的成员也参加选择；若选中当前内存请求者，令它本次申请失败，不为它结束别的进程。

三种来源在Process中记录为Input/Session/Reclaim，均通过Process::retire登记；先到的终止原因和来源不被覆盖。内核仍不可抢占，持卷锁或设备等待线程须完成内核睡眠契约规定的解栈与锁释放，不提前释放对象或发布作业完成。设备期限/隔离保证其收尾边界，不依赖用户态回调。不提供POSIX信号处理器或礼貌终止事件。

## 验证

按修改范围在 tests/TESTING.md 选择对应组合。test-job-stop.js 6 项和 test-job-events.js 4 项（另有 --background 1 项）分别覆盖停放安全点与会话事件。test-jobs.js的5项覆盖整组Ctrl+C、原始按键、组长先退、多个成员读等待、持卷锁等待慢磁盘期间取消。普通console9内检查空提示符/草稿/运行命令的Ctrl+C。回收9内仅用ShellBridge的mmtest-reclaim-harness保护无会话brokerqa控制器，Shell和命令均使用生产评分及选择规则。构建仍检查8KiB内核栈的6KiB预算。

## Recursive commands and history

A recursive copy or removal sets the group's write flag. A forced termination may leave a published prefix of the work. The Shell warns on abnormal termination and never replays recursive operations. Stopping leaves the group alive. Another session can commit the same volume before the group resumes.

Local history publication on normal exit runs after job cleanup and before the final directory commit. A failed commit leaves pendingSave set. A plain repeated exit or history save skips recording the retry, so it can confirm an already published change without replacing the history file again. See [history](user-shell.md#interactive-history).
