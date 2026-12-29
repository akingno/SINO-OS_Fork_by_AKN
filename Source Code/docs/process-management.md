# 进程创建、管理与记账

## 目录继承（11.3）

单用户系统没有 UID/GID 或应用等级。根 Shell 获得单一的目录根 `/`，当前目录从 `/home/user` 开始。系统卷只读，挂在 `/home` 的数据卷禁执行。普通程序可按父进程既有权利操作工作区并启动下级程序。设备归属、作业创建资格和只读卷约束不随目录传递。

`ProcessCreateSpec.startup_flags` 位于偏移 76，`INHERIT_FS=2` 可与 STARTUP_VECTOR 和 job 同用。SDK `CreateChild` 检测功能位并设置该标志。原始 `CreateProcess` 的零标志和旧布局继续显式传递目录。继承时不能同时提供 control、directory 或相应权利。原启动卷的两个字段保留，必须为零。未知位返回 S_INVALID，缺少父进程目录上下文返回 S_NOTFOUND，已关闭或不可委派的目录句柄返回 S_BADHANDLE。映像目录、标准流仍需单独指定。

内核在装载前按原句柄和权利保存根目录对象，另持有 cwd 快照。目录引用在构建回滚或进程清理时释放。停放和放行之间改变父 cwd 不影响子进程。线程共享所在进程的 cwd，子进程可独立切换。完整路径规则见 [VFS](vfs-core.md)，应用接口见 [文件对象](file-objects.md)。

## 启动向量与环境（11.1 E）

设置 STARTUP_VECTOR=1 时至少传 92 字节。偏移 80、84、88 分别为 envc、env_bytes、env_offsets。未设置时这三项必须为零。argv 指向连续的参数和环境字符串块，offsets 与 env_offsets 分别从各自字符串区起点计数。每项 NUL 结尾，偏移紧密连续。空向量的计数、长度、表地址为零，均空时共享块地址也为零。

内核按 64 位算术检查 `4*(argc+envc+2)+argv_bytes+env_bytes <= 131072`，超出返回 S_LIMIT。空参数合法。环境项按首个等号分隔，名称非空，值可为空。新程序用 `int main(int argc, char** argv, char** envp)`，两张表都以空指针结尾。StartupVector() 提供只读描述和标准流。QueryCliInfo 只在 argv 可完整表示时返回旧格式，超出返回 S_LIMIT。旧 ShellBridge RunSpec 与 SCS2 保持旧边界。

SDK 示例（调用者已有根目录和当前目录，hello-fixture.xqtb 由测试镜像提供）

```cpp
ProcessCreateSpec s{};
s.size = sizeof(s);
s.version = 1;
s.policy = PROCESS_STRICT;
s.image_directory = FS_AT_CWD;
s.path = (u32)"/boot/hello.xqtb";
s.startup_flags = INHERIT_FS;
const auto* io = StartupVector();
if (io) { s.in = io->in; s.out = io->out; s.err = io->err; }
const char* args[] = {"hello.xqtb", "one", "two"};
u32 pid = 0;
int wait = CreateProcessVector(&s, &pid, 3, args);
if (wait > 0) {
  ProcessCompletion result{};
  WaitProcess(wait, &result, 0);
  Close(wait);
}
```

CreateProcessVector 检查功能位，不补 argv[0]。省略第五参或传 nullptr 使用当前导出快照，传以空指针结束的表可替换环境，仅含 nullptr 时清空。初始 envp 与运行库的环境副本独立。名称区分大小写，同名取最后值。setenv、unsetenv 与 ExportEnvironment 在进程内串行化，创建前释放环境锁。getenv 返回借用指针，有效至下次成功修改环境。并发读者使用 `char** env=nullptr` 和 `ExportEnvironment(&env)`，用完只调用一次 `free(env)`。

## 创建与授权

`SYS_PROCESS_CREATE` / SDK `CreateProcess` 接收 92 字节、version=1（兼容 72、76、80 字节前缀）的 `ProcessCreateSpec`，成功返回 WAIT 完成句柄，并写入 EDX 指定的 u32 输出地址返回完整 PID。显式 `image_directory` 使用其下相对路径，FS_AT_CWD 接受绝对或相对路径；VFS 要求 LOOKUP|EXECUTE。FS_EXECUTE=256，FS_RIGHTS=511；工作区默认 FS_WORKSPACE_RIGHTS=255，不能通过 CAP_HOME、收缩或转授补出执行权。执行不检查后缀或 Unix x 位。可信 conhost 的设备权限仍独立核对。

规格显式提供 argv、标准流、根目录授权；仅支持 PROCESS_STRICT，caps=0。旧布局的 argv 最多 16 项、共 3072 字节，偏移连续且每项 NUL 结尾，最后 NUL 恰好结束字节块。CliInfo 为 version=2、3168 字节，仍在单页内。无隐式句柄继承；没有绑定的流为零。权限与终端绑定全部完成后才提交 PID、发布主线程。

conhost 以 control 创建根 pvsh，持有会话管理权。后续命令由 pvsh 直接选择映像和授权，父进程为 pvsh。所有创建的 request_id 都必须为零。

ShellBridge 每个运行令牌持有三条普通管道，输出由宿主实时读取。结束原因 5 已退役。旧 SPAWN、SPAWN_TRACKED、KILL、PROCESS_CANCEL、PROCESSES、PROCESS_GROUP 和 RUN_START/RESULT/READ/LIMITS 编号保留但返回 S_INVALID；SDK 封装及 Shell run/kill 删除。FEATURE_BOUNDED_RUN 退役，FEATURE_PROCESS_CREATE=8388608，FEATURE_FOREGROUND_JOB=16777216，FEATURE_PROCESS_FS=33554432，FEATURE_STARTUP_VECTOR=67108864，FEATURE_SYSTEM_SNAPSHOT=134217728，总掩码268427247。

创建规格的 size 必须等于系统调用长度，按 4 字节对齐，范围 72–4096。缺省 job 为 0，超过 92 字节的尾部必须全零。job=1 只接受会话根 Shell，control 和 request_id 必须为零。同一根 Shell 还可以填入本会话未首次放行的作业组长完整 PID，把新进程停放在该组。已放行的作业即使再次暂停也不能加入。2 至 128 保留。加载后复查 PID 输出，成功前 WAIT 句柄保持预留。详见[前台作业](job-control.md)。

## 管理、会话与完成

`ManageProcess(pid)` 使用完整 PID；只有目标父进程或目标会话管理者可取消。完成对象只有 PROCESS_WAIT，复制观察者不复制管理权。取消原因 CANCELED，code=0；内核回收、挂断和受控宿主运行走内部终止路径。第一终止事件不被后来的取消覆盖。

父进程退出清理时，逐槽将子进程 parent_pid 改为零（内核收养），不移交管理权。会话身份非回绕，与进程组独立；普通子进程继承会话。控制端最后引用关闭或挂断终止全部会话成员，内核等待持锁/设备线程解栈并分批清理。完成仅在全部执行资源释放后发布。会话最后成员退出不会隐式创建 Shell；conhost 发现根退出后关闭旧控制端、重新创建会话。

`GetProcessResult` / `WaitProcess` 返回 72 字节、version=2 的 ProcessCompletion：原32字节原因前缀后接 elapsed_us、cpu_us、user_us、system_us、children_us 五个 u64。结果重复可读，等待超时不取消目标、不改输出，关闭精确等待句柄只撤销该观察者。SYS_PROCESS_RESULT 的 EDX=1 选择阻塞，ESI=0..60000 tick；EDX=2 配合句柄 0 轮询任意作业，EDX=3 等待作业暂停或整组完成，其他 EDX 为至少72的容量。指定句柄的最终结果可重复读取。阻塞等待传入句柄 0 按当前持有的 WAIT 选择任意子进程或作业，消费规则见 [作业控制](job-control.md)。

## 查询与计费

`ListProcesses` 接收24字节 version=2 的 ProcessList，输出 stride 至少152的 ProcessInfoV2 前缀；`ProcessDetails(pid, info)` 要求父进程或会话管理者。列表可见不代表详细权限：普通调用者仅见本会话，零会话不见任何列表项；可信 conhost 可列全部。没有自身详细信息特例。

ProcessInfoV2 为168字节、version=2，调用者先填写 size/version，接受152..4096容量，写入已知前缀、保留尾部。字段含完整 PID/父 PID/会话、状态、线程数、开始tick与RTC、四项CPU微秒、VMA派生映像大小/栈预留/匿名与栈驻留、总驻留、名称及清零保留字段。状态0空、1活动、2清理、3构建、4终止、5等待、6停止。停止包括创建后尚未放行的作业。附加调度类别、进程最高有效级别、级别总数及清零保留字，保留152字节前缀协商。

总CPU时间复用PIT校准TSC和线程 runCycles；线程释放前累计到进程历史，不丢失退出工作线程。运行中的IRQ计入当前线程；调度主循环和空闲不归进程。用户/内核划分按10ms tick采样比例缩放，总和等于CPU时间；没有样本时全部归内核。elapsed_us 按10ms tick计墙钟时间，CPU字段单位微秒但不承诺微秒采样精度。子进程清理发布时把自身及子孙CPU累计给当时父进程；孤儿累计给内核，已定稿父完成记录不会追溯改写。

内存从活动VMA及residentPages派生，不把稀疏工作栈预留算为物理驻留。gcmd ps 显示PID、父PID、文字状态、开始时间、CPU和驻留；pvsh status 读取上一命令完成记录显示 elapsed_us/user_us/system_us。

`SYS_PROCESS_MANAGE` 保留 ECX=0 的单进程取消及 ECX=1 的继续操作。ECX=2（`CancelJob`）只允许本会话根 Shell 指定当前作业的完整组号（EBX），EDX 必须为零。零组号或未知标志返回 S_INVALID，自身和非根调用者返回 S_DENIED，本会话找不到该作业返回 S_CLOSED。组长可以已经退出。取消包括停放、停止及普通后代，禁止继续或加入，撤销未消费的停止通知。返回成功只代表接受请求，仍须 WaitJob 等待清理。ECX=3（`TakeShellInterrupt`）要求 EBX 和 EDX 为零，由前台根 Shell 消费本行中断，见[作业控制](job-control.md)。

验证入口与分步组合见 tests/TESTING.md；新增 test-process.js management 9项和create 4项，真实控制台用例核对ps/status消费。

旧ProcessInfo v1已从公共api.h删除；ShellBridge的旧ps格式使用task.h内的私有ProcessSnapshot，不是用户ABI。FEATURE_PROCESS_GROUP仍表示组回收机制，旧自身组查询已退役。单个短参数同时镜像到旧Arguments槽，正式结构化参数仍由CliInfo提供；测试必须按启动策略区分控制器和工作进程。

前台命令各自新建作业组，普通后代继承该组；终端流角色允许显式同会话/同组委派，但不隐式授予主客户端。作业完成、Ctrl+C及前台语义见[作业契约](job-control.md)。

ProcessInfoV2扩展至168字节，旧152字节请求和列表步长继续合法；新调度字段及CPU/回收解耦规则见task-subsystem.md。

ProcessCompletion仍为72字节v2：偏移24的原保留字为detail，0表示无附加原因，1（PROCESS_DETAIL_OOM）表示内存回收终止或不可恢复的缺页内存不足，2（PROCESS_DETAIL_STACK）表示当前线程触及栈保护区。偏移 28 为 fault_eip，保存 PROCESS_FAULTED 的出错指令地址，其他原因填 0。显式分配失败不把随后正常退出标记为OOM。宿主RunSession和pvsh共同消费该字段，后者显示`ended: not enough memory`。
普通内存范围事务的执行时间计入发起线程并参与反馈降级；进程退出后的清理仍归调度上下文。
