# VFS 引用、路径与文件操作

公共内核接口在 `src32/vfs/vfs.h`，后端操作表和注册接口在 `backend.h`；挂载表、活节点链表、引用计数与序列属于 `internal.h`。公共引用隐藏实现指针，不暴露legacy Node、RAM页数组或磁盘私有结构。正式 filesys、Shell 和系统程序均使用 OpenFile 与 v2 syscall，旧归属分流已删除，见 [file-objects.md](file-objects.md)。

磁盘后端使用独立 `src32/fs/block_device.h/cpp` 的设备/卷视图，原始设备身份、u64物理边界、LBA28/48 选择、对齐/只读、部分传输及flush契约见 [block-device.md](block-device.md)。`vfs/volume.h/cpp`负责运行时MBR/裸卷发现、只读probe接口、唯一候选/UUID选择及区间归属，见 [volume-selection.md](volume-selection.md)。卷视图不建立文件节点或隐含格式身份，格式校验由后端probe负责。

## 进程目录快照

WorkingDirectory 持有从进程授权根到 cwd 的 PathRef 链和显示名。新进程增加快照引用，Chdir 验证完整路径后替换所属进程的快照。GetCwd 与路径请求各自保活一份。相对路径以已持有的节点链初始化 walker，必须匹配授权根。绝对路径从同一授权根开始。可进入 /boot 和 /apps，跨越 /home 挂载点时由 VFS 解析，不能通过 .. 越出授权根。所有路径保留原始中间分量。输入和 GetCwd 拼写各受 4096 字节含 NUL 限制。

最终祖先版本检查通过后，在无睡眠区间增加链上每个目录的 cwd_pins。删除及移动在持卷锁和节点锁时复查，已固定的源、祖先和改名覆盖目标返回 Busy。普通引用不增加此计数。进程退出按清理预算逐层归还最后一条链。不会为每级目录分配用户句柄。

## 对象与所有权

`MountRef`、`NodeRef` 禁止隐式复制；`retain(source, empty_output)` 成功才建立新所有权，失败保持输出为空。`release` 清空引用，可重复调用，不分配、不阻塞、不访问设备。调用者必须显式释放引用，引用本身不通过析构隐式执行清理。`PathRef` 是挂载位置与节点引用的组合；复制该组合失败会回滚已取得的部分。名称、父目录导航栈及打开对象的游标/权利不存入共享节点。

后端注册表最多 16 个挂载，登记本身持有一份引用，表满返回 `Limit`。节点元数据通过 `kzalloc` 按实际活引用申请，不限制卷内文件总数；最后引用释放即移除活节点。相同挂载、相同 object_key 的活引用共用一个节点。查找当前使用活节点链表；没有常驻 inode 缓存、dcache 或 RCU。内部 `unregister_backend` 只用于未挂入命名空间的初始化回滚和独立测试，有节点或其他挂载引用时返回 `Busy`；没有动态卸载 syscall。

`load` 成功为后端对象建立保活条件，保证删除最后名称后 key 仍不能在该引用存活期间复用；失败由后端归还其部分资源。`forget` 与成功的 `load` 配对，必须不分配、不阻塞、不读写设备。若后端需要删除磁盘 inode 等延迟清理，在取得引用/执行修改时就须准备可接管的任务存储，`forget` 只能移交已经存在的记录。VFS 只同步归还自身固定大小元数据，不把设备清理塞入最后一次 release。

## 身份与版本

| 字段 | 含义与寿命 |
| --- | --- |
| `FileIdentity.mount_id` | 本次挂载的独立 u64 寿命身份，不回绕；重新登记获得新值 |
| `FileIdentity.object_key` | 后端卷内非零 key；ext2 将使用 inode 号，不使用名称、地址或 i_generation 代替 |
| `NodeStat.instance` | 本次内存节点实例的独立 u64 身份，全部释放后再装入会改变 |
| `NodeStat.change` | 挂载内 u64 序列分配的观察版本，装入和可见修改各取新值；活硬链接共享 |
| `NodeStat.directory_change` | 目录结构版本，与节点 change 分开；普通属性变化不会自动改变目录结构版本 |

这些值均不承诺跨重启有效；FileIdentity 也不承诺 inode 已释放且复用后永久唯一。`stat` 从后端取得 u64 大小、UID/GID/mode/链接数和时间，再填充内核身份与版本；失败不写输出。UID/GID/mode 是数据，不用于账户权限检查。

`prepare_change` 在后端副作用前预留 token 并保活节点；同一节点不能同时持有两个修改票据。`finish_change(ticket, changed)` 不再分配或申请版本号；没有可见效果时保持原版本，有真实效果时发布预留版本。短写后发生 I/O 错误时，核心按实际修改推进版本，并在 `IoResult` 中同时保留错误和已写字节数。取消、失败与退出也必须结束票据并释放保活引用。序列和引用计数耗尽返回 `Limit`，不允许回绕；测试用同一计数器实现缩小上界，不在正式路径提供重置或注入开关。

## 观察到 stage 的转移

`observe`保存观察引用。ABI层验证当前FILE句柄、类型和权利，再传入该对象持有的NodeRef与期望change。辅助接口检查名称当前仍绑定同一活节点且change一致，随后取得自己的父目录和目标引用。成功后原FILE句柄可以关闭；不能只提交失去保活条件的整数token。空/已释放的观察引用返回BadHandle，目录返回IsDirectory，其他未支持类型返回NotSupported。

缺目标使用显式 `Expectation::Absent`，不接受FILE引用或非零expected_change。`check_observation`再核对当前名称和版本：原地修改、名称替换、删除或删除重建均产生Changed；后端I/O/格式错误保持原错误。`release(Observation&)`在发布结束或取消时归还观察引用，单纯复核不消费它。Stage使用同一观察辅助接口。

## 后端操作与调用边界

`BackendOps` 定义 root/load/forget/stat、单名称 lookup、u64 cookie 目录迭代、u64 offset 范围读，以及 create/remove/rename/write_at/truncate/stage/publish/commit 的内部函数形状。root/load/forget/stat 是登记必需项，其余可选。`operation_status` 不执行后端操作；修改操作先返回只读错误，再判断可选操作是否存在。缺失操作返回 `NotSupported`，不默认成功。范围检查、VFS 结果节点预留与变更分派由 io.cpp 完成；用户 Object/Handle 和用户输出区准备属于上层执行器。

create 使用已解析父节点和最终名称，默认排他创建，非排他请求原子选择已有节点；rename 不覆盖；stage 提供未链接私有对象；publish 替换目录项使其引用新 inode，旧链接和读句柄继续引用旧 inode。`BackendOps.commit` 确认该卷在调用前已生效的修改全部持久化。后端发生设备写失败后，同一挂载的后续整卷提交必须继续返回错误。写接口已由脚本后端驱动正式核心实现，内部后端函数形状仍可随真实 ext2 细化，但不能放宽观察协议、替换语义或错误/实际效果的区别。后端调用可在线程内睡眠，不得重入会取得 VFS 锁的操作。检查与修改按下述串行区间执行；设备完成后回到原调用栈，不能重放已有副作用。

`Status`使用显式i32，与api.h的-1..-24映射一致；legacy错误值保持原含义。全部负值落在SYS_ANON_MAP的-32..-1预留区，SDK沿该区间解码。新核心不引用legacy的MAX_FILE/VFS_NODES，也不通过storage_tracks_node决定能力或只读属性。

## 可睡眠操作的串行区间

生产使用 `sync::Mutex` 和 `task::WaitQueue`，仅在线程上下文、IF=1 且无 IrqGuard 时进入可睡眠操作。内核仍是单核不可抢占；引用计数、活节点链和序列的无回调短更新不会切换线程，IRQ 不访问这些结构。宿主专项以相同的协作切换边界验证，不承诺 SMP 并发。

锁序为 Stage → 挂载提交/修改域 → 节点（按非复用 instance 升序并去重）→ 后端内部 → 设备通道。只读操作不取得卷锁。核心 Mutex 可在副作用前取消，并按登记顺序直接交接；任何可见修改之后，后端只能使用不可打断的内部/设备等待，完成或有界隔离后解栈。后端不得反向取得核心锁。全局拓扑锁只用于初始化挂载，不跨正常路径查找持有。

| 操作 | 持锁范围与发布点 |
| --- | --- |
| load/root | 同 key 首次 load 前挂入 loading 占位并保活挂载；竞争者按通知代数等待。成功发布唯一节点，失败/取消撤销占位并通知；成功 load 后取消配对 forget |
| lookup/stat/iterate/read | 持父目录或目标节点锁跨后端调用；read 的大小采样和读取属于同一区间。lookup 返回 key 后完成 acquire 才释放父锁 |
| write/append/truncate | 先取得卷锁，再以节点锁覆盖范围/EOF、ChangeTicket、后端修改及版本发布；部分 I/O 推进实际修改版本 |
| create/remove/rename | 卷锁覆盖检查与修改；相关节点按 instance 排序。目录移动的祖先检查在同卷域中进行，到该卷根即停止；普通引用不代表 Busy。create 默认排他；请求层显式传入非排他模式时，在父锁内返回已有且类型相容的节点，截断仍按请求执行 |
| stage | Stage → 卷，相关节点锁取得观察及属性快照，后端创建私有对象；后续变化由 publish 复核 |
| publish | Stage → 卷 → 父/数据/旧目标节点；检查、后端发布和版本状态更新一次完成。先解开节点锁，再释放观察引用 |
| Stage commit | Stage → 卷，卷锁稳定数据版本并排除所有修改；不持数据节点锁等待磁盘。重复确认、Changed 和历史确认序号保持原规则 |
| Directory commit | 仅持卷锁调用同一 commit_volume，允许并行读取目录和文件。所有 Stage/目录提交及修改共用该卷域 |
| resolve/resolve_parent | 每步锁当前目录，引用保活已走过的位置；不持全局锁等待。目录改名/删除交错按所经过目录的移动版本重验并有界重查 |

后端修改与提交共用挂载锁，确认覆盖调用前已生效的修改，后来的修改排在其后。后端不得另建平行整卷锁。提交可更新后端私有持久化状态，但不能在没有节点保护时修改读者可见的目录项/内容；后端内部锁负责其元数据一致性。

ChangeTicket 预留和发布版本，互斥由节点锁提供。prepare_change、check_observation、directory_move_status 已移入内部声明，供结构验证及内部组合使用；不是供其他子系统调用的公开接口。changing 保留为重复票据检测，不承担线程互斥。节点/Stage 调用者持有在途引用直到解锁；release 不与同一存储的使用竞争。

forget、release 和 OpenFile 分批释放不睡眠，沿用共享维护预算。detach/unregister 在挂载锁忙、有活动遍历或目录变更时返回 Busy；维护夹具保留清理状态，下轮再试。最终磁盘清理由可睡眠线程执行；10.2 的后台回收必须取得同一卷域，不能从调度维护上下文直接调用。

## 路径与固定挂载设计

路径分量与最终名称分开处理。遍历保留有界位置栈，`..` 仅退回本次已走过的位置；Beneath 起点不可越过。每个目录持有非回绕 u64 ancestry_version，删除/移动在持节点锁时令版本先变奇、完成后恢复偶数。遍历逐级采样自己的目录版本，在分量返回和最终输出前重验；相关移动正在进行时先等该节点锁释放，再清空输出、从原始路径重查，最多尝试 8 次。持续变化可耗尽次数并返回 Again；解析失败不重放后端副作用。无关目录移动不使本路径失效，不再使用全挂载版本。固定挂载接入与活动遍历/命名空间修改互斥；remove/rename 在可能睡眠的预检前登记 namespace_writers，挂载检查期间拒绝进入修改，避免挂载点在检查中被移走。此计数只保护固定挂载管理，不参与路径失效判断。引用保证寿命，目录版本重验保证移动期间不沿混合祖先链扩大授权。

路径缓冲4096字节（含NUL），单名称255字节。内核入口显式区分KernelAbsolute与Beneath，使用带长度的内核字节视图，不隐含cwd。ABI层复制并准备用户路径后调用walker；每个目录句柄以本次起点为边界，祖先移动不授予新位置的父级权限。

固定挂载表记录被覆盖目录的位置，命名空间根单独登记；挂载只允许接入已经可达的父挂载，阻止循环、重复覆盖和挂载根叠加。取消挂载仅作为没有活引用/子挂载时的初始化回滚接口，不提供用户动态挂载能力。挂载记录保活被覆盖目录，不保留普通打开目录的整条祖先链。目录移动的父链检查带固定步数预算，损坏或循环有界失败；根和挂载点保持 Busy；普通目录可在打开或临时引用仍存在时移动，空目录也可删除。

`PathView.length` 不包含结尾 NUL；空路径、空指针或路径内部 NUL 返回 Invalid，长度达到 4096 返回 NameTooLong。KernelAbsolute 必须以 `/` 开始且不传 anchor；Beneath 必须传目录位置且路径不以 `/` 开始。重复 `/` 和 `.` 被接受；根的 `..` 留在根，Beneath 在本次起点遇到 `..` 立即 Denied，即使后面会重新进入也拒绝。非目录上的后续分量或末尾 `/` 返回 NotDirectory，缺少任意分量保持 NotFound，后端 I/O/格式错误原样返回。符号链接暂时返回 NotSupported，不跟随或伪装成缺失。

`resolve`返回持有引用的最终位置。`resolve_parent`只解析已存在的中间目录，并复制最终普通名称到ParentPath，不查询或创建最终目标；末尾斜杠记录为require_directory，由创建/修改入口检查目标类型。根没有可修改的最终名称，返回Busy；最终点/点点返回Invalid。请求内按实际分量数分配引用栈，最多容纳4095字节路径的全部分量；不在8KiB线程内核栈上放长路径副本或大数组。失败释放已走过的位置，输出所有权保持为空；成功转交最终位置并清理其他帧。

`attach_root/attach_mount` 在后端登记后建立固定拓扑；后者记录被覆盖目录的引用，拒绝重复覆盖、隐藏旧子树中的接入及挂载根叠加。正常遍历进入被覆盖目录时跳入新挂载；`..` 退回本次记录的可见父位置。通用父链检查从挂载根上行时，使用挂载记录取得被覆盖目录的真实父目录，而不调用该挂载根 inode 的普通 `..`。`BackendOps.parent` 仅返回卷内实际目录父 key；目录硬链接不受支持。挂载/回滚接口只供初始化使用，必须在向用户授予目录引用之前完成固定布局。

`namespace_change_status`保护卷根和挂载点，不以普通目录引用数判 Busy。成功删除空目录后，活节点标记 deleted；所有新 lookup、iterate、create、移入和路径起点检查返回 NotFound。后端保留未链接但有引用 inode 的身份，直到最后引用释放，不能复用为另一目录。删除非空目录仍返回 NotEmpty。改名检查同卷、类型及目标父链；移动到自身/后代返回 Invalid，跨卷返回 CrossDevice，循环/超过 2048 步返回 Loop，损坏父 key/类型返回 Corrupt。检查与修改在卷锁内完成。

## 目录授权

授权沿用现有 FS_* 句柄权利，目录边界采用 [Linux pathname lookup](https://docs.kernel.org/filesystems/path-lookup.html) 的显式相对起点/受限遍历思路。Linux 完整权限与并发 rename 模型不直接搬入：PAVONIS 不检查 UID/GID/rwx/ACL，Beneath 在引用栈上限制范围，并对并发目录移动执行版本重验。

DirectoryAuthority持有唯一目录位置与可授予权利上限；AuthorityContext是该对象及当前句柄权利的借用视图。复制/委派只收缩视图，分享同一对象，不重新绑定目录或增加整条祖先引用。在途操作由对象层持引用保活整个打开状态；关闭阻止新请求，最后释放须等待在途引用归还；子目录open才建立独立对象，以子目录自身为边界。OpenFile持有目录内容，独立VFS不另建对象池、引用计数或句柄代数。

CAP_HOME 只在受信任代码取得已配置工作区根时使用，后续已授予目录/文件操作只看 FS_*。UID/GID/mode 是保存的数据，不赋予目录范围外访问、内核执行或控制台权限。权限检查先于路径解析/后端访问；用户路径副本在准备阶段复制。只读与后端支持仍由现有操作预检/分派分别判断。普通文件打开后按固定 READ/WRITE 操作，不沿其硬链接名称重新扩大目录授权。

可信启动由内核配置的SystemSource持有系统目录和预先解析的控制台程序节点/版本。专用解析从该目录开始，拒绝其他挂载和错误节点，普通AuthorityContext不产生SystemSource。初始化不接受用户提供的挂载、目录对象或可信标志；相同路径、UID或可执行mode不替代可信来源。

filesys_acquire_directory按归属校验旧节点或新 OpenFile，再复用纯directory_rights/delegation_rights判定；ProcessCreate 与内部 RunSpec、交互启动沿该调用链检查。新请求进入统一执行器，旧请求保留 legacy 行为，具体分流见 ext2-readonly.md。

接口在 `authority.h`，实现只依赖公共 FS_* 常量和新核心。bind_directory_authority 只供内核用已解析位置创建对象；authority_context 的 current_handle_rights 必须来自已经验证 cookie/类型/代数的真实 Handle，不能由用户伪造。视图本身不拥有引用、不另记句柄身份；新请求必须校验实际句柄；在途请求所需视图由 Object 引用保活，不能在复用对象存储后继续使用旧借用。对象/句柄保活继续由现有 Object 层负责。

directory_rights 对空/未知请求位返回 Invalid；不足的句柄权利或缺少 DELEGATE 返回 BadHandle，越过目录边界返回 Denied；后续只读返回 ReadOnly、缺少后端操作返回 NotSupported。authorize 只判权、不读取 metadata 或调用后端，因此不把只读/格式支持混为账户权限。常用请求对应关系如下：

| 操作 | 目录视图所需权利 |
| --- | --- |
| Lookup / Stat / Iterate | LOOKUP / 无内容权利 / ENUM |
| ReadAt / WriteAt、Truncate | READ / WRITE |
| Create / Remove | LOOKUP+CREATE / LOOKUP+REMOVE |
| Stage / Publish | LOOKUP+CREATE+WRITE |
| Commit | COMMIT |
| Rename | 源 LOOKUP+REMOVE；目标 LOOKUP+CREATE，调用 authorize_rename |
| 显式委派 | DELEGATE，加所有请求位；只传实际请求位，不自动附带 DELEGATE |

Root 是内核配置，不经目录操作 authorize；Rename 必须使用双侧检查。authority_resolve 要求 LOOKUP 和请求位后调用同一 Beneath walker；authority_parent 在所选操作检查后解析父目录。open_directory_authority 只为显式子目录 open 建新对象，并把其上限缩为请求权利；attenuate_authority/delegate_authority 只是同一对象的新视图，不分配、读盘或增加目录 NodeRef。文件对象使用 file_authority 检查固定 READ/WRITE 和 Stat，不再向其父授权查询权限；Stage 的对象状态与创建时授权由 OpenFile 持有。

grant_workspace_root 先检查 CAP_HOME，再绑定内核配置好的工作区根，不接收用户绝对路径，也不调用 storage_tracks_node。readonly 不会被 CAP_HOME 或 FS_WRITE 吞掉，继承了写权的严格子进程也无需重新持有 CAP_HOME。普通账户信息仍只作 metadata 保存。

configure_system_source在可信初始化中解析控制台程序并保活节点/change；resolve_system_program从系统目录解析，返回普通程序或显式ConsoleHost用途。不同挂载的同名文件被拒绝，ConsoleHost必须匹配预配置活节点且change未变，否则返回Changed。SystemSource不由普通open/dup/委派产生，普通启动相同文件不获得SYS_CONSOLE权限。

用户缓冲准备、对象关闭与预算清理的契约见下文。

## 普通文件页缓存

系统卷在 `register_backend` 时只传入 `read_cached`，显式保证挂载期间普通文件内容和属性不变。只有只读挂载可以声明这个保证。活节点复用 `load` 的普通文件属性，节点释放时丢弃快照。路径、权限、节点版本和加载器读前读后核对仍走原接口。

可写 ext2 同时注册 `read_cached` 和 `invalidate_file`。每次有效非空读取都先由后端 stat 核对当前文件大小和卷状态。卷进入 Faulted 后即使页已驻留也返回原故障。数据卷只读回退不注册缓存。普通只读句柄不能自行取得属性快照。

`read_at` 在节点锁内完成请求上限及 EOF 检查，再按 4 KiB 文件偏移查页。连续未命中区间合并读取，命中页由 Pin 持有，临时映射只覆盖复制。完整请求成功以后才尝试补齐首尾残页，补齐失败不改动确认结果，不缓存残页。文件末页的 EOF 以外部分清零。缓存页或索引分配失败时仍返回后端已经提供的内容。同一文件读者复用节点锁，读取其他文件不持有全局缓存锁等待设备。

MM 缓存只持有数值身份，关闭文件后可重新命中。重新挂载分配新身份，旧页只能被淘汰。目录和路径仍可能读盘。缓存只含干净副本，压力回收参见 [MM 契约](mm-access.md)。

定位写和追加共用 `write_locked`。后端报告修改、确认字节或错误时，在节点锁内摘除原文件的内容编号。截断进入后端后同样处理。新建和 Stage 拿到非零 key 后先摘除同号记录，再检查返回协议并收养节点。打开已有文件不触发此操作。改名、删除名字及 Stage 发布不改变文件内容编号，硬链接共享同一份内容，替换后旧句柄仍指向旧文件。所有写入、屏障和提交继续同步交给 ext2。

读者持有节点引用及节点锁直至填充完成，因此同一文件的写者只能在填充前或完成后修改内容。失效不分配内存。旧编号进入待清理链，调度维护每次至多移除一页，已持有的旧页由最后一个引用释放。

## 范围与修改分派

定位 I/O 采用 u64 文件位置和有界 u32 单次传输，64 KiB 仅限制一次调用。请求超过 IoMax 返回 Limit，非零传输的空指针返回 Invalid，offset+bytes 的 u64 溢出返回 FileTooLarge，均在后端 stat/读写前拒绝；有效零长度允许空缓冲，不查询大小或传输数据。内核数据区的有效性与容量由上层准备阶段保证。

读先检查范围，再按实际大小裁剪 EOF；成功、短读、洞内容与设备错误分开。EOF 返回 Ok/0，不调用 read_at；洞由后端提供零内容，错误不会转成零填充成功。后端报告的字节数必须对应已完成的连续前缀，超出请求或 EOF 裁剪后的上限时返回 Corrupt/0。错误时只保证报告字节数内的数据有效。append 在当前串行操作内读取 EOF 后执行一次有界定位写，不建立隐式共享游标；truncate 接受 u64 长度，不受单次 I/O 大小限制，格式上限由后端返回 FileTooLarge。

参考 [Linux VFS 的独立 inode/file 和 rename 语义](https://docs.kernel.org/filesystems/vfs.html)，替换发布改变目录项关联，已打开节点和其他硬链接继续保留旧 inode。发布可见性与持久化确认分开；不把原子命名空间替换解读为同步磁盘失败时可以回滚。后端 `MutationResult` 报告 status/changed，`WriteResult` 另有实际 bytes；包括零传输字节但已有属性效果的错误，也通过 changed 推进版本。成功传输字节与 changed 矛盾或超量报告返回 Corrupt，并保守失效旧观察。成功的结构修改必须报告 changed=true，不能用空成功冒充实现。

创建结果预留使用持有挂载资源的 `NodeReservation`，`reserve_node` 在调用后端前分配节点及实例/change 序列。create 要求同挂载、同类型的预留和空 NodeRef；未预留返回 Invalid，跨挂载预留返回 CrossDevice。后端调用前的检查失败保留该预留供调用者取消/调整；调用后消耗预留。`release(NodeReservation&)` 可重复取消，不访问设备。

create/stage 的成功 `CreatedNode` 带已保活的新 key 和元数据，这份保活等价于 load 的成功结果；VFS 直接接管，不在可见创建后重新 load/分配。后端失败不转交保活资源，若失败已经产生可见修改则明确报告并推进父目录版本。backend 必须保证新 key 不与活节点冲突；违约类型/key 返回 Corrupt，而不是继续用错对象。上层 Object/Handle 与用户结果区须在请求准备时预留，VFS 不代替对象系统。对已有打开节点的 truncate 不分配结果对象，其调用者也须先完成打开结果预留。

remove/rename 接受 ParentPath，复用已解析父目录与最终名称，不在后端重新拼接路径。末尾斜杠要求目录，类型错误分别返回 IsDirectory/NotDirectory；目录非空由后端返回 NotEmpty。rename 的父挂载不同返回 CrossDevice，目标存在返回 Exists；结构保护与父链检查在修改票据增加引用前完成。票据为修改的目录、原节点和新节点预留版本；成功或错误中实际发生的效果统一推进，纯失败保持旧值。

`Stage` 自持旧目标观察与私有节点。stage 成功后原 FILE 观察引用可关闭，私有数据可范围读写；目标存在时继承 UID/GID/mode，缺目标默认 UID/GID=0、mode=0644。初始数据为空且 links=0；具体时间由后端按系统 RTC 语义设置。扩展元数据支持通过 observed_key 由后端检查，不支持时拒绝 stage，不能只复制几个属性就悄悄丢弃其他属性。

publish 预留所有版本后再次核对名称和旧 change，仅把该私有 inode 绑定到目标；旧 inode 的链接属性版本也更新，旧读句柄继续读取旧数据。后端 publish 的 changed=true 必须表示新 inode 确已绑定，即使随后返回 I/O 错误；此时 stage_info 仍报告 published=true/durable=false，不谎报回滚。changed=false 的失败保持私有 stage，可在目标仍匹配时重试。发布完成归还旧观察，stage 持有新 inode 供提交确认，之后 Stage 数据读写返回 Busy；重复 publish 只检查所发布版本，不再次执行替换。

Stage 的 commit 在发布前返回 Again，确认发布版本时调用同一个整卷提交后端。I/O 失败保留 published 状态。成功保存该版本的历史 durable 确认，当同一版本重复请求时可直接返回历史结果。同一 inode 后来定位写、append、改名或删除等使版本改变时，publish/commit 返回 Changed，历史 durable 仍保持。`stage_info` 不做设备 I/O，其身份属于新 inode，published_change 指向被发布版本。release(Stage) 可重复调用，取消私有对象或归还已发布引用，不撤销发布、不隐式 commit；后端 forget 按已准备任务移交清理。

目录提交每次调用句柄所在卷的后端，覆盖该卷所有目录和文件中此前已生效的修改。通过挂载点连接的其他卷各自提交。只读挂载返回 `ReadOnly`，缺少提交回调返回 `NotSupported`，这两种情况在设备访问前判定。

## 请求准备与执行

参考 [Linux 用户内存访问 API](https://docs.kernel.org/core-api/mm-api.html#user-space-memory-access) 的先检查/复制用户输入、再使用内核副本，以及不可缺页复制前必须确保映射的边界。Linux 的用户复制可失败、可睡眠，并不承诺设备读或修改可以回滚。请求执行器在访问后端之前准备用户区并取得输入快照。真实适配器在原调用栈恢复用户页 OOM；准备阶段的 NoMemory 直接返回，execution_started 区分是否已经进入执行；不再提供 RetryPoint 或自动重放协议。设备错误可能已经改变文件内容，不能靠再次调用掩盖。

`request.h/cpp` 提供唯一内部 `execute_request`，不是新 syscall 或 v2 线格式。输入头先复制到有界内核副本，再由 codec 解成内部 RequestSpec；路径完整复制，数据区和结果头检查范围/重叠并全部准备后，才校验真实句柄 cookie/类型/代数/当前权利。PreparedRequest 只活在本次调用，返回前归还在途引用、取消未发布预留并释放路径及传输缓冲。每次非空 I/O 在执行前申请最多 64 KiB 的内核缓冲：Write 立即复制输入，Read/DirectoryRead 向内核缓冲写入已确认前缀。后端返回后重新准备用户输出再复制，不保存跨睡眠可直接解引用的用户映射。对象适配器的 acquire/drop 必须保活整个打开状态；10.1 B 已由 filesys_adapter 通过现有 Object 表实现，用户页 OOM 和取消覆盖已由稳定 fstest 故障探针承担。

| 请求 | 统一执行器准备 | 准备后执行 |
| --- | --- | --- |
| Open / mkdir | 输入头、路径；验证请求权利；预留打开对象/句柄及空内容 | lookup，必要时预留节点再 create/truncate；无失败点的对象发布 |
| Read / Write | FileIo 内核副本、完整数据区和 u64 范围 | 新取 FILE/Stage 借用并检查权利，范围 I/O |
| DirectoryRead | 读写头、完整数据区且不重叠 | 新取目录借用、ENUM 检查、调用统一记录编码器；仅成功发布续读头 |
| Remove / Rename | 请求、全部路径 | 新取双侧目录授权、解析父位置、挂载/结构检查和修改 |
| Stage / Publish / Commit | 输入、路径/观察参数、完整结果区 | 新取授权/观察节点；Stage 先预留打开结果；版本核对、发布/持久化及状态输出 |
| DirectoryCommit | 完整的 `CommitInfoV2` 读写头 | 校验目录句柄及 `FS_COMMIT`，提交所在卷并报告结果 |

UserRegion 使用 32 位用户地址，范围用 u64 计算，拒绝回绕、单次数据超限、输入头/数据/结果重叠；DirectoryRead/Stat/Publish/Commit/DirectoryCommit 允许结果头恰好复用整个读写输入头，但禁止与数据区重叠。路径输出可别名，因为执行前已复制。copy_path 适配器逐段准备到 NUL（含 NUL，最多 4096 字节），不能要求整段 4096 字节都已映射。准备返回的映射只用于下一次睡眠之前的立即复制；后端执行后重新准备数据输出和结果头，失败不重放执行。读输出准备失败时已交付字节数为零，不能把留在内核缓冲中的前缀返回为用户可见成功。

打开结果通过适配器预留对象/句柄的空存储，不建立平行对象池；reserve在后端lookup前完成，publish不分配、不访问用户内存且不能失败。新目录的挂载引用也在create前取得，成功后只转交所有权，不在可见创建/截断后为结果再分配或retain。取消把预留内容移交同一清理所有者。

decode/encode 回调只处理已复制/准备字节，不得调用 uaccess、分配或访问后端；codec 必须检查准确结构大小/版本，encode 容量由 decode 确认。DirectoryRead 把已准备数据和活目录节点交给统一的 `read_directory` 编码器。缺少 `BackendOps.iterate` 时返回 `NotSupported`。目录结果头只在成功时发布，包含中途出错前已经验证的安全前缀。Publish/Commit 和 DirectoryCommit 对已授权的有效对象即使失败也输出其实际 published/durable 状态。其他错误不写成功结果头。

Stage 的 READ/WRITE 用于本次创建的私有数据，COMMIT 只从来源目录当前权利继承；创建时不持有 COMMIT 的 Stage 不能在以后提交。输出准备或重入不扩大这些权利。

## 目录 v2 与弱一致续读

采用 [Linux getdents64](https://man7.org/linux/man-pages/man2/getdents.2.html) 的变长完整记录、64 位身份/续读位置、类型 UNKNOWN 思路。其文件系统相关 cookie 不供用户解释；这里固定 40 字节 DirPageV2 与 24 字节 DirEntryV2 头，名称加 NUL 后补零至 8 字节，最长记录 280 字节，不返回每项大小/change，也不逐项 load/stat。Linux 的完整类型编码和隐式 file position 不照搬，调用者显式回传本目录的 u64 cookie。

后端枚举参考 [Linux ext2目录遍历和位置校正](https://codebrowser.dev/linux/linux/fs/ext2/dir.c.html)。修改版本可用于重新扫描当前块，不把任意目录修订变成用户必须重启的S_CHANGED。采用弱一致性：稳定目录不漏不重，修改期间允许新旧项重复/遗漏；记录仍须合法，续读仍须有进展。块内位置校正与格式检查由后端负责。

每页只调用一次 `BackendOps.iterate`。后端读目录块前调用 `DirectorySink::scan` 扣除整块字节数，每页最多读取 64 KiB 目录数据。后端按位置将同一块内的名字逐条交给 `emit`，通过 `skip` 记录已检查的空槽或填充区的安全续读点，到达目录末尾时调用 `end`。`emit` 和 `skip` 的下一位置必须严格前进。任一方法拒绝后，后端立即停止；编码器保留已经接受的记录和续读点。稳定续读可在下一页重新读取当时所在的块。

`read_directory` 无需分配或额外取得节点引用。完整记录装下才推进；出错、扫描额度用完或输出区填满时，已推进的安全前缀以 `done=0` 返回，续读从未完成处重试。跳过空槽可以返回零记录但前进的页。没有安全进展时，返回原错误、扫描额度不足的 `Again` 或首条装不下的 `Limit`。非法记录、未前进的提交和无终点的空成功返回 `Corrupt`。失败不发布结果头或 cookie。`decode_directory_request` 和 `encode_directory_result` 只处理已复制或准备的 v2 头。

DirPageV2 的 size/version/reserved 是输入校验，buffer/capacity/cursor 是请求，used/count/done 是输出（忽略其输入旧值）；成功只更新输出和 cursor。SDK 的纯字节助手检查容量、对齐长度、名称/NUL/补零/类型、记录数和前进关系，支持未对齐缓冲，不把 object_key 当作持久观察 token。回调式 read_page 保留原请求，仅对 Again 自动重试至多两次；失败头保持原值，读取失败后的数据不保证回滚。

api.h与SDK共用目录v2声明，并通过sizeof/offsetof及i386编译检查布局。目录编码器只处理v2，不增加新核心的v1兼容执行分支。

## 文件 v2、名称与 SDK

参考 [Linux 定位读写及 O_APPEND](https://man7.org/linux/man-pages/man2/open.2.html)、[stat 的逻辑长度/分配量区分](https://man7.org/linux/man-pages/man2/stat.2.html) 和 [fsync 的持久化边界](https://man7.org/linux/man-pages/man2/fsync.2.html)。保留显式 u64 位置、共享 inode 身份、追加时在同一修改边界选择 EOF；不采用隐式 file position 或 Linux 的全套 errno/libc。PAVONIS 继续直接返回 S_* 负值，ReadOnly/NoSpace/Corrupt/FileTooLarge 不折叠成 Denied/Io，不设置全局 errno。发布可见性与持久化确认仍独立，关闭不隐式 commit。

api.h 固定 FileIoV2=32、FileStatV2=56、StageSpecV2=32、CommitInfoV2=56，均 size/version=实际大小/2；全部偏移有静态断言。用户地址/句柄/单次容量是 u32；位置、长度、allocated_bytes、mount_id/object_key、change、commit_sequence 是 u64。追加只允许 WriteAt 且 offset=0，普通文件和未发布 Stage 均适用。名称 255、路径缓冲 4096（含 NUL），整个路径先校验分量长度再解析，不裁剪也不消除 a/../b，非法请求不将截断名称交给后端。

FileReadAtV2 和 FileWriteAtV2（含 APPEND）优先返回已确认的正字节数，即使随后遇到错误。本次完成零字节时返回原错误或成功值 0。定位读写按返回值推进文件偏移和缓冲区，追加仍以 offset=0 提交未写的后缀。SDK 将结果交给调用者，由调用者发起续传。后续调用如果仍无法传输，就返回当次错误。

BackendStat报告实际allocated_bytes，允许稀疏文件分配量小于长度，不能从length猜测；只读取自挂载属性。BackendOps.commit返回状态及非零u64确认序号，成功零序号为Corrupt。序号在挂载生命周期内由后端实际确认后推进，不增加磁盘格式；不能用VFS change或临时计数冒充成功。Stage保存历史确认序号，重复确认不再次同步，之后Changed仍保留历史durable/sequence。

`DirectoryCommitV2` 经 `SYS_DIRECTORY_COMMIT` 使用 `CommitInfoV2`。授权要求有效目录句柄及 `FS_COMMIT`，权限或句柄不符时返回 `BadHandle`，结果头保持原值。通过授权后，结果头报告目录本身的身份与 `change`，`published=1`。提交失败时 `durable=0`、`commit_sequence=0`，成功则 `durable=1` 并返回非零确认序号。`FileCommitV2` 使用 Stage 句柄确认发布版本。

abi.h/cpp 的 file_request 仅将原文件 syscall 参数规范化并按参数大小分类 Shared/Legacy/V2，不执行业务；在读取用户结构前即可选路。OpenRequest/RenameSpec 和 Remove 参数布局保持共用。编译期检查打开请求用到的四个 `RequestFlag` 与 `OPEN_*` 取值一致。新核心 codec 拒绝 Legacy，绝不按 v2 读取短旧结构。decode_file_request/encode_file_result 接到同一 execute_request，不新增 syscall switch 业务实现。Stat/Publish/Commit/DirectoryCommit 与 DirectoryRead 一样是完整准备后的读写头，只允许恰好复用整个输入头；数据/头重叠仍拒绝。Stat 失败不写输出。

SDK的 `file_v2.h` Client共用这些结构，经无所有权传输层发起原syscall；sdk.h本机包装调用同一Client。定位I/O不收窄u64，Stat/Commit响应校验后才交给调用者；目录包装复用安全迭代与最多两次Again重试。身份比较只比较两个同时保活FILE的mount_id/object_key，不把关闭后的值当永久token。Stage使用expected_file+expected_change或EXPECT_ABSENT，整数change不充当保活引用。

## 打开状态与两段释放

参考 [Linux VFS](https://docs.kernel.org/filesystems/vfs.html) 的独立打开 file 与共享 inode、最后打开引用的 release 和 inode evict 分工。Linux 的部分释放允许阻塞，[workqueue](https://docs.kernel.org/core-api/workqueue.html) 也有独立工作线程；PAVONIS 采用已有 Object 最后引用通知、filesys_close 与 filesys_release_step 的两段边界，重资源在 MaintenanceBudget 下接续，不引入另一套引用计数、句柄身份、队列或工作线程。

`open_file.h/cpp` 定义打开内容，持有类型、权利上限、节点或目录授权或 Stage，以及释放阶段。`allocate_open_file` 分配内容并接管预留附件，`open_file_reservation` 对接请求的空结果容器，`publish_open_file` 验证绑定后转为 Live。复制打开对象分享同一内容。独立 open 各自拥有打开内容，其 `NodeRef` 可以指向同一 inode 并读取该节点的当前 `change`。APPEND 仍是一次显式操作。

状态为Reserved→Live→Closing→释放存储，未发布失败直接Reserved→Closing。close_open_file幂等且先撤销可见性；Live的可选私有通知只执行一次，Reserved取消不通知。已有task::objectClosed通知的适配器不得重复通知等待者。目录权利同时撤销，节点/挂载为清理保活；close不遍历或访问设备，最后存储释放须等待在途引用归还。

release_open_file_step 直接接收原清理 job 的 u32 cursor 和共享 MaintenanceBudget，自动逻辑关闭未发布结果；先分批清理附件，再逐项归还固定引用，最后释放内容。每次回调检查/实际资源工作/引用归还/固定存储释放分别按 Validate、附件实际种类、Reference、Unmap 收费；不生成或重置私人预算。附件每步必须推进 cursor 并实际收费，或明确返回装不下的下一步原子费用（至多 Turn−1），无进度假成功作为 Corrupt 有限终结。游标、附件和引用均由清理所有者持有，禁止借用用户地址或旧 syscall 栈。

附件的 step/finish/failed 及上下文在任何可见创建前预留，失败分配不接管它们。成功 finish 只作固定大小销毁；step 的首个错误停止重试，failed 以不分配/不读盘的固定步骤把剩余附件移交后端预留的待检查记录。该记录必须已经持有其所需的独立节点/挂载保活条件；交接完成之前 OpenFile 的引用不会归还，之后记录继续防止 key/挂载提前复用。原 Object 清理可以有限完成并取得错误状态，不把永久设备故障变成进程完成等待。这里不定义 ext2 孤儿格式或自动修复调度。

失败创建、Stage取消、最后close和退出共用释放所有权；request执行器通过ReservedOpen/RequestBinding使用同一打开内容。

## 设计取舍与验证

参考 [Linux VFS 的 inode/file 分离及硬链接模型](https://docs.kernel.org/filesystems/vfs.html)：共享节点保存对象状态，打开对象另外保存游标和权利。完整 Linux 缓存、RCU 与可睡眠销毁机制不适合直接搬入当前内核；这里用显式引用与最后引用即释放，后端清理受上述非阻塞契约约束。版本不使用磁盘 ctime 或 ext2 i_generation，因为它们不能替代内核实例身份和持续有效的观察引用。

内部key、大小、偏移、cookie和token均为u64。挂载容量、链表查找和后端细节属于内部实现；独立核心不提供旧RAM/FAT适配器。io、authority、request和OpenFile分别承担范围/修改、授权、准备执行和分批释放职责。

用户态工作区路径、目录扫描、补全和原子行替换共用 `user/platform/include/fs_client.h`，见 [文件客户端契约](fs-client.md)。

引用/路径/范围、authority/prepare/cleanup、dirabi/sdk/client及block/selection统一使用稳定 [VFS宿主专项](../tests/host/vfs/README.md)，11组43项直接编译正式实现。另有 [私有VM隔离](volume-isolation.md)4项，使用仅ShellBridge编译的固定后端/失败脚本，验证真实卷读取、旧提交/冷恢复与预算释放；普通镜像无该夹具。脚本失败不代表真实页表OOM或ext2格式检查。按 [模块选测指南](../tests/TESTING.md)选择，不自动执行全部组。

## 10.2 A 内部写入与回收接口

BackendOps.write_at 显式接收 WriteIntent::Positioned/Append；append 在原卷锁/节点锁内取得 EOF 后传 Append，普通 WriteAt 到 EOF 仍为 Positioned。PublishResult 的 binding 与 effects 独立：只有 Published 使 Stage.published 成立，effects 即使出现在 NotPublished 错误中也推进变更票据。Published 的故障返回不回退为未发布，用户 v2 结构不变。

ReleaseFence 嵌入预留所有者，ReclaimSink 显式交给 forget；默认内核引用使用挂载级接收器。ReclaimJob 在副作用前取得 MountRef，提交后由队列持有，不能通过待释放的 NodeRef 保活。run_reclaim_batch 在现有 commit_mutex 下执行有预算批次，More 出锁后重排，失败先转交预留 repair 存储再归还 fence；不自动重试设备写。take_reclaim 从 runnable 队列摘除任务，设备等待不构成 runnable 工作。

OpenFile 先释放无磁盘附件，再带自身 fence 归还引用，封闭接收器后等待；等待不修改 cursor 或虚构预算消耗。Object 的 Waiting 移出 runnable 清理链，活动槽位和所属 pending 保持到最终释放；generation 复核与等待登记在短临界区内完成，完成早于登记时重新入队。任务不能访问已销毁的 OpenFile。

开机启动一个 IF=1 回收工作线程，无任务时等待队列通知；任务由同一 commit_mutex 串行化，每批共用一份 MaintenanceBudget，批末释放卷锁；设备等待允许其他线程派发，不附加固定 tick 暂停。运行中的设备等待从 runnable 队列摘除，不向主循环报告忙工作。ShellBridge 的合成后端开机自检通过真实 Object 清理和睡眠批次验证成功/错误移交；普通镜像没有该测试后端。

修改请求在执行前通过 RequestAdapter.reserve_reclaim 预留独立完成条目；BackendCallContext 显式传入同一个 ReclaimSink，并由核心提供本次挂载的借用引用，后端预留任务时取得自己的 MountRef。局部路径/节点、失败的 create/stage 结果和发布后观察引用也沿这个接收器释放。请求结束，finish_reclaim 封闭并交接条目：空条目固定大小释放，非空条目交给现有 Object 清理服务；没有额外用户句柄或对象池。普通文件最后关闭也显式归属发起线程的 ObjectCleanup，不依赖跨睡眠全局 owner；调度退出清理的显式 owner 保持优先。进程的 pending 只在任务完成/失败移交后递减一次。实际 ext2 的最后引用与截断回收已接入这些接口；任务的块树游标、属性块和 inode 保留记录均先于副作用预留。生产任务的 commit_after 在批次出锁后重新取得同一卷锁完成提交，再归还 fence；首错隔离/资源移交始终在卷锁内完成。合成自检不替代真实镜像的磁盘回收与 Linux 检查，具体覆盖见 ext2-write-order.md。

ObjectCleanup 在 Objects/Final 只剩 pending 时登记进程唤醒并离开 reap 队列；最后一次 pending 归零清除登记再入队，不影响 HLT 或其他进程的内存回收选择。开始退出清理时清零运行中累计的释放页统计，保持 pending 及其资源归属。

## 进程根与挂载权限（11.3 0-4）

挂载的 readonly 和 executable 独立设置。执行默认关闭，只有系统根显式开启。目录授权的 FS_EXECUTE 允许尝试查找程序，最终文件所属挂载决定能否执行。路径不提前折叠，跨挂载的 `..` 沿已验证的祖先链返回。进程路径使用带 base 的 PathView，绝对路径也要先核对 base 与授权根一致，然后从该根重新遍历。没有 base 的显式目录操作仍只接受相对路径。详见 [进程目录契约](file-objects.md)。

## 宿主契约测试

宿主 VFS 专项直接调用 `grant_workspace_root`、`delegate_authority` 和 `open_directory_authority`，隔离检查目录授权与委派。`prepare_change`、`check_observation` 和 `directory_move_status` 分别供节点变更、观察一致性和移动边界测试使用。这些入口不属于用户 ABI。

## 同卷条件修改（15.5）

Linux 1.0 fs/ext2/namei.c 的 subdir 沿父关系比较 inode，do_ext2_rename 在竞争后重试。这里沿用对象身份检查。自动重试可能把替换物纳入删除，因此冲突交给调用者。逐层持锁重验需要在每次操作重新解析多条路径并去重节点。禁止移动则会让暂停的作业长期阻塞 rename。这里使用更保守的乐观检查。

- 由授权目录读取挂载身份和 u64 修改序号，**先取号再解析所有操作数**。挂载拓扑在用户进程运行期间固定。仅支持同一可写卷。名称变化以及内容写入、截断均在 commit_mutex 内先比较条件并在进入后端前消耗一个序号，包含 Stage 数据写入。创建未命名 Stage、读取、节点重新装入和提交不改变序号。后端失败也可消耗序号。耗尽返回 Limit，禁止回绕。
- 在同一序号范围内，路径、祖先、最终绑定与已观察内容不可能被其他修改改变。每次成功的排他创建、正长度写、首次发布或删除仅推进一次，调用者只使用预期后继，永不通过重新取号继续原操作。其他位置写入也可能触发 Changed。序号只作冲突检测，不是权限或秘密，原有授权和 Stage 目标检查照常执行。
- SYS_FILE_CONDITION 追加在现有编号之后，复用原请求解码和执行器。基础 ABI、磁盘和句柄不变。保留 Stage、卷、节点、后端锁序，不跨调用持锁。检查失败不发出对应后端操作。后端或输出失败可能已有副作用，调用者停止，不重放。引用仍由每次请求和句柄持有方释放，取消沿用进程清理。
- gcmd 的 cp -r 与 rm -r 使用此条件。按路径长度和可用句柄限制遍历，资源不足停止。整树允许部分完成。未来服务并发写入较多时可把冲突范围细化到多个祖先和内容版本，不能跳过同一临界区的证明。
