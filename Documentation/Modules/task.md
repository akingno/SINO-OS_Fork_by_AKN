# 进程、线程与调度

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先从 task.h 和对应操作进入，跨子系统只能使用公开接口。进程状态、唤醒原因以及退出后的引用释放要一起核对。

## 阅读入口

相关文档按需查阅。[task-subsystem](../../Source%20Code/docs/task-subsystem.md)、[process-management](../../Source%20Code/docs/process-management.md)、[identifier-lifetime](../../Source%20Code/docs/identifier-lifetime.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/task/task.h`](../../Source%20Code/src32/task/task.h)
- [`src32/task/process.cpp`](../../Source%20Code/src32/task/process.cpp)
- [`src32/task/scheduler.cpp`](../../Source%20Code/src32/task/scheduler.cpp)
- [`src32/task/thread.cpp`](../../Source%20Code/src32/task/thread.cpp)
- [`src32/task/wait.cpp`](../../Source%20Code/src32/task/wait.cpp)
- [`src32/task/memory.cpp`](../../Source%20Code/src32/task/memory.cpp)
- [`src32/task/reclaim.cpp`](../../Source%20Code/src32/task/reclaim.cpp)

## 何时查看其他模块

改变页表或分配策略转 [内存管理](mm.md)。改变锁与中断边界转 [同步与中断](sync.md)。改变进程组前台语义转 [控制台、终端与键盘](terminal.md)。

## 开发约束与补充说明

task 子系统契约见 [task-subsystem.md](../../Source%20Code/docs/task-subsystem.md)。C ABI 入口在 task/entry.cpp；调度/中断在 task/scheduler.cpp，Thread 等待成员在 task/thread.cpp；加载器持有源节点引用，按页读取并核对源版本，不共享整文件加载缓冲。

- 64 个用户进程，另有独立内核进程槽；全局 1024 个稳定线程槽，每进程 64 条记录（含首线程和 EXITED），最多 255 个本地句柄。全局 1024 个对象，完成记录另有 64 项

- 每线程内核栈 8 KiB 可用，槽底 4 KiB 保护页不分配物理页。两张栈页逐页分配，优先高端池，由调度上下文回收。低端回收同分排序只计来自低端池的栈页。构建检查 6 KiB 栈预算，验收按 TESTING.md 选测。

- 原地睡眠及终止解栈专项 `test-kernel-sleep.js <ShellBridge 目录>` 3 项，先 `--list`。Terminating 允许内核解栈但禁止返回 Ring 3；最后一个内核调用栈退出后才进入 Cleaning。系统调用保存现场后开 IRQ，内核不可抢占。详见 TESTING.md。

- task::step 按三类六级、每级普通/设备唤醒 FIFO 的总长度快照限制候选，至多派发一个线程；设备/锁唤醒仅在剩余时间片非零时优先，睡眠不刷新额度；对象等待按索引/代数/原因定位，Yield/等待/有限运行期限使用可撤销堆，退出进入独立回收队列，不在正常调度/唤醒中全扫线程。主循环 IF=0 复查后调用 idle_halt（sti/hlt/ret）。仅空闲策略变更选 process 8 + shell-waits 4 + 普通启动 1，RTC 待办变化加 rtc-driver 1；就绪、对象等待或定时队列的公共路径变更选 process 8 + 三类 waits 26 + shell-waits 4 + 普通启动 1 + test-task-queues.js 6（--list），合计 45。task_schedule_stats 为 68 字节宿主观察布局，不是用户 ABI。

- 回收优先级独立于 CPU 调度。可信启动 conhost 为 −800，兼容进程默认 200，独立严格进程默认 400，带交互 CliInfo 的进程按终端前后台在 0 与 200 间切换。兼容且至少有一项能力的进程可查询自身评分，并在 0–400 内调高。

- 独立启动、宿主 managed run 和新终端会话根进程以自身完整 PID 为组号。`SYS_PROCESS_CREATE` 创建的普通子进程继承调用者的组及评分加 100，评分限于 0–400。交互命令各自建立以完整PID为号的作业组，普通后代继承；Shell单独一组。`SYS_PROCESS_GROUP` 已退役；进程组由内核维护、宿主观察验证。

- 首线程、用户工作线程和内核线程共用全局创建核心；TID 为每槽 20 位代数加 11 位非零槽号，失败预留不耗代数、末代释放后退役。Join 记录内嵌线程槽，不消耗私有 Object；主线程与内核线程不可被用户 Join。ThreadCreateSpec 为 28 字节 v2（末字段 stackBytes，0 表示默认）。定时堆按全局线程槽加进程节点定容，回收资格/低端评分与设备退出待办使用计数，实际链表按预算清理。

- PID 是正整数 `(每槽 24 位代数 << 7) | (进程槽 + 1)`，仅完整比较；失败预留不消耗代数，资源回收完成才复用槽。Object 为每槽 32 位不回绕代数；Handle 保持 `(23 位 cookie << 8) | (句柄槽 + 1)`，cookie 按槽号全局计数、均衡选空槽，不按进程重置。达到末代后退役/返回 S_LIMIT，详见 [identifier-lifetime.md](../../Source%20Code/docs/identifier-lifetime.md)。PID 专项 `test-pids.js <ShellBridge 目录>` 8 项、宿主 `test-identifiers.js` 6 项（均 --list），追加条件见 TESTING.md。

工作栈驻留和准入专项 `test-stack-memory.js` 4 项；ps 页数为匿名加工作栈驻留，全局回收按全部用户驻留、页表和实际内核栈页比较。Low/Critical 背景进程不新增线程。门禁只在安全用户边界停车，持锁内核路径先解栈；有等待者的事务之间先 FIFO 让出。调度按校准 TSC 累计执行周期，睡眠不计费。实际设备阻塞的终止进程满 100 tick 后允许转选，其他受害者仍串行清理。

通用创建 CreateProcess/ProcessCreateSpec（92 字节 v1，兼容 72/76/80 字节前缀，startup_flags 支持 STARTUP_VECTOR=1 与 INHERIT_FS=2），request_id 必须为零，job=PROCESS_NEW_JOB 仅限根 Shell。完成记录 72 字节 v2、CliInfo 3168 字节 v2，仅旧布局 argv 3072/16。SDK CreateProcessVector 默认传当前导出环境，普通镜像私有 hello 用 test-console.js --startup 1 项。ManageProcess 按完整 PID 核对父进程和会话管理者，完成对象仅 WAIT。FS_EXECUTE=256，工作区默认不带执行权。独立 test-process.js management 9 / create 4 及分步选测见 TESTING.md。契约见 docs/process-management.md。旧 Spawn/Kill/Cancel/Processes/Run 系列、TERM_DESKTOP_RUN 和终端操作 12–16 退役。

可信conhost固定系统类，其他用户进程四级反馈（2/4/8/16tick累计额度，400tick代数提升）；回收评分不参与CPU调度。ProcessInfoV2为168字节并保留152字节前缀。调度字段/延迟专项2项（--latency单选1），控制台负载专项1项，完整分步选择见tests/TESTING.md，契约见docs/task-subsystem.md。

内存等待者参与受害者选择，选中申请者只失败其请求；有存活作业时Shell受保护，OOM完成detail=1（72字节不变）。普通范围在线程内分批合作让出；退出清理按前次实际派发时长配额，无就绪线程时放宽、上限5ms，批次至多256单位。conhost由内核init监督，短于1秒退出时退避1秒。新增控制台/性能/宿主分组选测与4项 diagnostics见tests/TESTING.md。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 调度、故障回收 | src32/task/scheduler.cpp:step / interrupt；task/process.cpp:serviceCleanup；src32/entry.asm | `regression.ps1 -Suite process`；8 项 |
| 进程组 | src32/task/process.cpp:createProcess / terminal::prepareCreate / reclaimLowest | `regression.ps1 -Suite 'process,cli,shell-waits'` 13 项、`reclaim` 9 项、普通启动 1 项；契约 docs/os-interface.md |
| 统一分批清理与地址空间门禁 | task/process.cpp:serviceCleanup / serviceTransactions、object.cpp、task/wait.cpp | `test-cleanup.js <ShellBridge 目录>` 4 项（--list）；完成发布、门禁和退出接管，追加规则见 TESTING.md |
| 完成记录 | src32/task/process.cpp:serviceCleanup / SYS_PROCESS_CREATE / SYS_PROCESS_RESULT | `regression.ps1 -Suite completion`；契约 docs/os-interface.md |
| 进程完成阻塞等待 | src32/task/process.cpp:serviceCleanup / user_completion_result / waitCondition；tests/guest/completion_tests.cpp | `tests/host/test-completion-waits.js <ShellBridge 构建目录>`（6 项）；契约 docs/os-interface.md |
| 对象等待中的用户缓冲区 OOM | task/memory.cpp:recoverUserPage、task/process.cpp:waitCondition、task/wait.cpp:observeMemoryWait / handleClosed、object.cpp:handle_close | `tests/host/test-memory-waits.js <ShellBridge 目录>`（13 项，先 --list）；共用原 WaitKey/期限/join 占用和清理路径，选测组合见 TESTING.md |

Remote 开发版在加载器最终检查前保留已安装映像的 NodeRef，进程清理进入 Interactive 时释放。InstallInstance 按 Live 进程返回 PID 与版本记录序号，查询不按名称猜测。对应 test-boot.js --remote 的 versions 用例。
