# VFS 节点、挂载与观察引用

公共内核接口在 `src32/vfs/vfs.h`，后端操作表和注册接口在 `backend.h`；挂载表、活节点链表、引用计数与序列属于 `internal.h`。公共引用隐藏实现指针，不暴露 legacy Node、RAM 页数组或 ext2 结构。这里不定义用户 ABI，现有文件接口仍遵守 [file-objects.md](file-objects.md)。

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

`prepare_change` 在后端副作用前预留 token 并保活节点；同一节点不能同时持有两个修改票据。`finish_change(ticket, changed)` 不再分配或申请版本号；没有可见效果时保持原版本，有真实效果时发布预留版本。短写后再发生 I/O 错误仍须按实际修改推进版本，并单独返回 I/O 错误，不能假装回滚。取消、失败与退出也必须结束票据并释放保活引用。序列和引用计数耗尽返回 `Limit`，不允许回绕；测试用同一计数器实现缩小上界，不在正式路径提供重置或注入开关。

## 观察到 stage 的转移

`observe` 是保存观察引用的内核辅助接口，供后续 FileStageV2 接入。对于已有目标，ABI 层先验证当前 FILE 句柄、类型和权利，再传入该对象持有的 NodeRef 与期望 change。辅助接口检查名称当前仍绑定同一活节点且 change 一致，随后取得自己的父目录和目标引用。成功后原 FILE 句柄可以关闭；不能只提交一个已失去保活条件的整数 token。空/已释放的观察引用返回 `BadHandle`，目录返回 `IsDirectory`，其他未支持类型返回 `NotSupported`。

缺目标使用显式 `Expectation::Absent`，不接受 FILE 引用或非零 expected_change。`check_observation` 再核对当前名称和版本：原地修改、名称替换、删除或删除重建均产生 `Changed`；后端 I/O/格式错误保持原错误。`release(Observation&)` 在发布结束或取消时归还观察引用，单纯复核不消费它。实际 stage 数据、publish 和 commit 分派由范围 I/O 层接入，不把本辅助接口称为已经实现用户 FileStageV2。

## 后端操作与调用边界

`BackendOps` 定义 root/load/forget/stat、单名称 lookup、u64 cookie 目录迭代、u64 offset 范围读，以及 create/remove/rename/write_at/truncate/stage/publish/commit 的内部函数形状。root/load/forget/stat 是登记必需项，其余可选。`operation_status` 不执行后端操作；修改操作先返回只读错误，再判断可选操作是否存在。缺失操作返回 `NotSupported`，不默认成功。真正的范围检查、输出对象预留和变更分派由后续 I/O 层完成。

create 使用已解析父节点和最终名称并排他创建；rename 不覆盖；stage 提供未链接私有对象；publish 替换目录项使其引用新 inode，旧链接和读句柄继续引用旧 inode；commit 单独确认所请求版本的持久化。可写半边目前只是内部边界，可随真实 ext2 后端细化，不能据此放宽观察协议、替换语义或失败状态。没有为了未实现写操作新增状态机。所有获取/后端调用遵守当前单核串行、同步返回模型；不得在同一挂载回调中重入 VFS 修改。将来设备等待可挂起时必须重验拓扑和观察，不能直接保留当前串行假设。

`Status` 使用显式 i32，与 `api.h` 的 -1..-24 映射一致；原 -1..-13 数值不变，新值先声明，legacy 现有行为不切换。全部负值仍落在 SYS_ANON_MAP 的 -32..-1 预留区，SDK 原有按预留区解码的实现无需修改。这里不引用 legacy 的 MAX_FILE/VFS_NODES，也不通过 storage_tracks_node 决定能力或只读属性。

## 路径与固定挂载设计

路径分量与最终名称分开处理，参考 [Linux pathname lookup](https://docs.kernel.org/filesystems/path-lookup.html) 的 component walk、mount 跳转和 lookup-parent 边界。Linux 为并发 rename/RCU-walk 维护复杂的重验和缓存；这里使用当前单核不可抢占、同步后端的串行约束，解析请求自己持有有界位置栈，不给每个目录永久保存祖先引用。若将来 I/O 等待可挂起，必须增加拓扑重验，不能把该串行假设当成异步安全性。

新核心路径策略为 4096 字节缓冲（含 NUL），单名称仍为 255 字节。公共内核入口显式区分 KernelAbsolute 与 Beneath，使用带长度的内核字节视图，不隐含 cwd；ABI 层在 9.2/10.1 先复制并准备用户路径。路径解析、父目录结果和挂载管理不新增 syscall、用户结构或磁盘格式，后续 9.3/10.1/10.2 沿用这些边界。对目录句柄的解析以本次起点为边界，祖先移动也不授予新位置的父级权限。

固定挂载表记录被覆盖目录的位置，命名空间根单独登记；挂载只允许接入已经可达的父挂载，阻止循环、重复覆盖和挂载根叠加。取消挂载仅作为没有活引用/子挂载时的初始化回滚接口，不提供用户动态挂载能力。挂载记录保活被覆盖目录，不保留普通打开目录的整条祖先链。目录移动的父链检查带固定步数预算，损坏或循环有界失败；根、挂载点及额外直接持有引用的目录自身保持 Busy。

`PathView.length` 不包含结尾 NUL；空路径、空指针或路径内部 NUL 返回 Invalid，长度达到 4096 返回 NameTooLong。KernelAbsolute 必须以 `/` 开始且不传 anchor；Beneath 必须传目录位置且路径不以 `/` 开始。重复 `/` 和 `.` 被接受；根的 `..` 留在根，Beneath 在本次起点遇到 `..` 立即 Denied，即使后面会重新进入也拒绝。非目录上的后续分量或末尾 `/` 返回 NotDirectory，缺少任意分量保持 NotFound，后端 I/O/格式错误原样返回。符号链接暂时返回 NotSupported，不跟随或伪装成缺失。

`resolve` 返回持有引用的最终位置。`resolve_parent` 只解析已存在的中间目录，并复制最终普通名称到 `ParentPath`，不查询或创建最终目标；末尾 `/` 记录为 require_directory，9.1 C 的创建/修改入口必须据此检查目标类型。根没有可修改的最终名称，返回 Busy；最终 `.`/`..` 返回 Invalid。请求内一次分配按实际分量数计算的引用栈，最多容纳 4095 字节路径的全部分量；不在 32 KiB 入口栈上放置长路径副本或大数组。所有失败释放已走过的位置，输出所有权保持为空，成功位置转移所有权后清理其他帧。

`attach_root/attach_mount` 在后端登记后建立固定拓扑；后者记录被覆盖目录的引用，拒绝重复覆盖、隐藏旧子树中的接入及挂载根叠加。正常遍历进入被覆盖目录时跳入新挂载；`..` 退回本次记录的可见父位置。通用父链检查从挂载根上行时，使用挂载记录取得被覆盖目录的真实父目录，而不调用该挂载根 inode 的普通 `..`。`BackendOps.parent` 仅返回卷内实际目录父 key；目录硬链接不受支持。挂载/回滚接口只供初始化使用，必须在向用户授予目录引用之前完成固定布局。

`namespace_change_status` 接收操作自身持有的唯一临时节点引用：根/挂载点总是 Busy，普通目录有额外直接引用才 Busy，文件读引用不阻止替换。持有后代不额外引用或锁定其全部祖先。`directory_move_status` 同时检查挂载、类型、直接引用和目标父链；移动到自己/自己的后代返回 Invalid，跨挂载返回 CrossDevice。父链最多前进 2048 次，循环、过深或自指链返回 Loop，无效父 key/非目录父节点返回 Corrupt；后台错误保持原值，不执行 rename。9.1 C 在分派实际 remove/rename 前调用这些检查，9.2 另外接入目录权利与清理。

正式加载/读取路径在 10.1、OpenAt/目录授权/Shell 在 10.2 接入；届时删除旧路径，不把 legacy 适配为新后端。测试脚本只验证新核心，不变更旧调用者。

## 设计取舍与接入

参考 [Linux VFS 的 inode/file 分离及硬链接模型](https://docs.kernel.org/filesystems/vfs.html)：共享节点保存对象状态，打开对象另外保存游标和权利。完整 Linux 缓存、RCU 与可睡眠销毁机制不适合直接搬入当前内核；这里用显式引用与最后引用即释放，后端清理受上述非阻塞契约约束。版本不使用磁盘 ctime 或 ext2 i_generation，因为它们不能替代内核实例身份和持续有效的观察引用。

内部 key、大小、偏移、cookie 和 token 按 u64 保留后续大文件和 ext2 边界；挂载容量、链表查找与 BackendOps 写接口仍是可替换的内部实现。新核心独立于 legacy，不提供旧 RAM/FAT 适配器。正式只读调用者在 10.1 为 ext2 探针和加载/读取路径，可写文件对象、writer 的观察转 stage 与 Shell 在 10.2 全量接入并删除旧路径。范围/修改分派属于 9.1 C，授权与分批清理接入属于 9.2。

验证使用 [VFS 引用专项](../tests/development/vfs/references/README.md) 和 [VFS 路径专项](../tests/development/vfs/paths/README.md)，直接编译正式 mount/node/path/observation 实现；后端脚本与分配失败注入只在宿主测试中。启用条件和后续整理条件见 [模块选测指南](../tests/TESTING.md)。
