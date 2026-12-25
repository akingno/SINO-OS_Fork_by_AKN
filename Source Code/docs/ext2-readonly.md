# 只读 ext2 后端（10.1 A–C）

实现位于 `src32/fs/ext2/`，通过现有 BackendOps、DirectorySink、有界 Volume 与卷选择器接入。普通和 ShellBridge 均在 init 线程中于 `storage_init` 之后、测试夹具之前执行开机挂载；失败记录 Status，继续启动旧系统。普通 Shell、程序加载仍使用 legacy；10.1 B 已接入新目录句柄上的正式 v2 syscall，C 的故障/退出验收已接入，10.2 普通工作区切换尚未开始。

默认唯一合法候选、允许裸卷、只读；设置构建环境变量 `SINO_EXT2_UUID` 可按 UUID 选择，接受带连字符或连续 32 位十六进制。UUID 必须非零，构建先规范为小写。变量必须在整个构建开始前设置，默认验收不要设置。支持 MBR 主分区；LBA28 的 128 GiB 边界由现有块设备层统一执行。

UUID 由生成的配置头通过 `-include` 传给编译器，避免 PowerShell 5.1 的引号传递问题；`build.json.ext2Uuid` 为规范化的 32 位十六进制或 null。日志中的 UUID 使用标准连字符格式，64 位数只有一个 `0x`。失败标明 select/parse/register/attach 阶段；无可用卷显示 not found，但 `ext2_boot_status` 保留原始 Busy/NotFound。区间 Busy 也输出跳过诊断，不能覆盖更强的格式/I/O 错误。

`mount(inventory, policy, claims, out, covered)` 仅在尚未交付命名空间的静止启动阶段调用。covered=null 挂根，否则挂指定目录；context 与 MountRef 保活到启动结束。选择、解析、注册或挂接失败按逆序释放；不提供运行时卸载接口。已有新根时，旧隔离夹具跳过启用。

## 格式与只读边界

Linux creator、revision 0/1、1/2/4 KiB 块、合法 128..块大小的二次幂 inode 步长。按小端字段解码；校验块组、备份超级块/GDT/保留 GDT、bitmap、inode 表范围和重叠。数据与间接指针不能指向这些元数据区。未知/不支持的特性明确拒绝；允许 ext_attr、resize_inode、dir_index、filetype、sparse_super、large_file、btree_dir 的只读布局，journal/extents/64bit/meta_bg 等不准入。

按需读取 inode；load/forget 成对计数，forget 不分配、不阻塞、不访问设备。临时块缓冲在每次操作内独立持有；间接块只在本次操作中复用。直接及一二三级间接映射支持 u64 偏移，空洞清零，实际分配量来自 i_blocks × 512。跨块 I/O 失败保留已确认字节；上层沿用 VFS 的部分完成规则。单次最大 64 KiB，不用整文件缓存。

probe 只读并校验超级块；选中后挂载按块读取 GDT 并验证描述符/根目录。Group 每组 16 字节，挂载期间常驻；标准组大小的近 128 GiB 卷，4 KiB 块约 16 KiB 表，1 KiB 块约 256 KiB 表。每次读取按需申请最多 3 个独立间接块缓冲，目录另用 1 块；直接块读取不申请这些缓冲。探测使用 1 KiB 超级块缓冲，挂载期间另有一个 GDT 块缓冲。它们与后续 10.3 的 64 KiB 请求传输缓冲优化无关。

除根 inode 2 外，低于超级块 first_inode（revision 0 固定为 11）的编号返回 Corrupt。零链接数或非零删除时间同样拒绝。`chattr +c` 的 0x4 仅表示压缩意图，可照常读取；已压缩块 0x200、压缩错误 0x800、extents 和 inline-data 布局标志返回 NotSupported。

lookup 和 iterate 使用同一目录块扫描器。迭代在读块前扣除完整块的扫描预算；验证 rec_len、对齐、块边界、名称与 inode 范围；cookie 为磁盘字节位置，落在记录中间返回 Again。枚举跳过空槽及点目录项，旧格式返回 Unknown 类型，不逐项 stat。实际 HTree 目录按兼容线性布局读取，lookup 不受单页扫描预算限制。

软链接和设备/FIFO/socket 只识别，不跟随或读取。UID/GID 的高低位、07777 权限位、链接数与时间可读；不执行 Unix 权限或 ACL。外部 xattr 指针仅做范围校验，内容不修改。10.2 A 已补齐同一后端的写回调；本页的只读挂载仍注册为 readonly，并保留只读 Volume，核心及后端共同拒绝修改，不调用 write/flush。显式可写挂载的准入与语义见 [写入契约](ext2-write-order.md)。

`ext2_boot_status`、`vfs_volume_claims`、`ext2_temporary_buffers`、`ext2_inode_pins` 为宿主只读观察符号，不是用户 ABI。另有 `vfs_live_nodes`（含加载中/预留节点）、`vfs_open_states`（含预留/关闭中状态）、u64 `vfs_mount_references`（挂载总引用数）。计数在实际申请/保活与物理释放处更新，不引入遍历或 I/O。占用计数在 Claims 登记/释放时更新。仅旧数据盘时为 1，挂上 ext2 后为 2，坏卷/歧义失败后回到 1；成功时挂载引用=2，失败时为 0，节点/打开状态/临时缓冲/inode pin 均为 0；根由挂载表保活，不常驻额外 NodeRef。

稳定验收见 [后端专项](../tests/host/ext2/README.md)，真实镜像来源见 [长期样本](../tests/fixtures/ext2/README.md)；临时 syscall/故障验收见 [开发专项](../tests/development/ext2/README.md)。

## 10.1 B：正式文件 syscall

filesys.cpp 按创建时的归属分流，同一 DIRECTORY/FILE/STAGING Object 类型保留。过渡标记只在旧 FileObject 的首字段；新 payload 为 OpenFile。新句柄拒绝 v1，旧句柄在准备输出前拒绝 v2，双向跨归属 RenameAt 返回 CrossDevice。RenameSpec 只取一次快照，后续选路与执行共用；睡眠后仍重新校验实际句柄身份。新根的对象不被当作可信 /boot，程序加载继续走旧授权。

新分支经 file_request → execute_request → VFS → ext2。真实 RequestAdapter 用 uaccess 准备整段缓冲、逐页复制路径；每次返回映射后立即复制，后端返回再准备输出。acquire/drop 持有现有 Object 引用，不建立平行引用池。用户页 OOM 沿原调用栈恢复，执行开始后的内核申请失败不重放；C 已验证真实输出页 OOM 恢复。

结果对象先 allocate_open_file + object_new + handle_reserve；句柄内部 rights 最高位只表示尚未发布，get/duplicate/close 均拒绝，不能由用户指定。后端成功后 publish_open_file + handle_publish 不分配、不睡眠。失败 handle_cancel 归还同一 Object；逻辑关闭、维护预算分步释放继续由 object_cleanup_step 执行。保留状态不是新的用户权利或 ABI。

filesys_root_directory 是可信内核绝对路径入口。SCS2 op8 在 ShellBridge 中把新根交给严格进程，使用统一的 process_run_start → filesys_acquire_directory → SYS_START_DIRECTORY。读取会话只交付 READ|LOOKUP|ENUM|DELEGATE；只读修改拒绝验收显式使用第二个权限上限为 FS_WORKSPACE_RIGHTS 的目录对象，不授予 EXECUTE。旧 /boot 执行目录独立按现有 pending_boot 机制显式交付，用于子进程委派；原 SCS2 START 不取得此授权。真实根目录读取在可睡眠的内核工作线程中完成；会话替换/过期时，未交付结果由该工作线程自己的临时句柄表释放。正常镜像没有此工作线程或 ext2qa 程序。

目录 commit 先检查 FS_COMMIT；无权返回 BadHandle 且结果头不变。有权在只读卷返回 ReadOnly、published=1、durable=0，设备命令数不变。子进程只能收缩目录权利，路径逃出子目录返回 Denied；缺少句柄权利仍为 BadHandle。测试入口、清单摘要、实际权利组合见开发验收 README。

根目录工作线程只在 START_ROOT 首次需要对应授权时创建，任务完成即退出；创建失败原样返回错误，不占用开机线程基线。未发布句柄取消仅退回仍为该槽最新值的 cookie，已发布身份不回收。

## 10.1 C：故障与回收

仅 ShellBridge 的严格启动、只读打包 `/boot/ext2qa.snx` 精确 inode 与 `c-read-anon/c-read-table/c-dir-anon/c-dir-table` 参数可绑定实际页目录，注入一次 Anonymous/Table 分配失败。新缓冲置于未映射 PDE；恢复后核对字节摘要和目录游标、后继页，不重放请求。可写同名副本不触发注入，普通内核没有该门控。

共享 VM 的 isolated 私有夹具可指定 1–8 个唯一且卷内的 `faultSectors`。工具生成只针对 read_aio 的 blkdebug EIO 规则，QMP 同时核对配置/后端路径、容量与只读属性；规则内容不能变化。真实 ATA 错误计数增长，文件返回完整确认的 512 字节，目录交付首个完整叶块的记录；续读返回 S_IO，目录游标不再推进。原始样本与私有副本完整哈希不变。

退出/取消用例观测同一文件四个读线程（一个设备等待、三个相同节点锁等待），以及不同锁队列中的深路径线程。完整 TID 来自探针日志，布局来自仅 ShellBridge 的 `ext2_probe_thread_layout` 常量（GCC/i386 当次构建，只读观察，非用户 ABI）。请求终止后设备尚未完成时，不能发布完成记录；无关严格进程仍运行。释放会话根后，打开状态、活节点、临时缓冲和 inode pin 归零，挂载引用/claim 均保持 2，Object 引用与活槽回到启动基线。

宿主后端稳定入口为 `tests/host/test-ext2.js` read 16 / reject 9，长期样本和生成脚本为 `tests/fixtures/ext2/`。VM 开发专项、具名注入门控及线程布局符号登记在 INDEX，10.2 C 由正式调用者承接覆盖后删除；本阶段未切换普通 Shell 或实现写入。

开机 rollback 场景保持超级块完整而清零根 inode mode：选卷成功并持有 claim 后，parse 返回 Corrupt，卷占用回到旧盘基线 1。终止检查额外要求节点锁等待者立即唤醒，只保留正在等设备的线程，并验证终止后的无关进程与 HLT 进展；OOM 的实际等待页必须是探针公布的输出缓冲页。
