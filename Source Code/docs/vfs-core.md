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

## 设计取舍与接入

参考 [Linux VFS 的 inode/file 分离及硬链接模型](https://docs.kernel.org/filesystems/vfs.html)：共享节点保存对象状态，打开对象另外保存游标和权利。完整 Linux 缓存、RCU 与可睡眠销毁机制不适合直接搬入当前内核；这里用显式引用与最后引用即释放，后端清理受上述非阻塞契约约束。版本不使用磁盘 ctime 或 ext2 i_generation，因为它们不能替代内核实例身份和持续有效的观察引用。

内部 key、大小、偏移、cookie 和 token 按 u64 保留后续大文件和 ext2 边界；挂载容量、链表查找与 BackendOps 写接口仍是可替换的内部实现。新核心独立于 legacy，不提供旧 RAM/FAT 适配器。正式只读调用者在 10.1 为 ext2 探针和加载/读取路径，可写文件对象、writer 的观察转 stage 与 Shell 在 10.2 全量接入并删除旧路径。路径 walker 属于 9.1 B，范围/修改分派属于 9.1 C，授权与分批清理接入属于 9.2。

验证使用 [VFS 引用专项](../tests/development/vfs/references/README.md)，直接编译正式 mount/node/observation 实现；后端脚本与分配失败注入只在宿主测试中。启用条件和后续整理条件见 [模块选测指南](../tests/TESTING.md)。
