# 只读 ext2 后端（10.1 A）

实现位于 `src32/fs/ext2/`，通过现有 BackendOps、DirectorySink、有界 Volume 与卷选择器接入。普通和 ShellBridge 均在 init 线程中于 `storage_init` 之后、测试夹具之前执行开机挂载；失败记录 Status，继续启动旧系统。Shell、程序加载和文件系统调用仍未切换到新根（10.1 B/C、10.2 另行实施）。

默认唯一合法候选、允许裸卷、只读；设置构建环境变量 `SINO_EXT2_UUID` 可按 UUID 选择，接受带连字符或连续 32 位十六进制。UUID 必须非零，构建先规范为小写。变量必须在整个构建开始前设置，默认验收不要设置。支持 MBR 主分区；LBA28 的 128 GiB 边界由现有块设备层统一执行。

UUID 由生成的配置头通过 `-include` 传给编译器，避免 PowerShell 5.1 的引号传递问题；`build.json.ext2Uuid` 为规范化的 32 位十六进制或 null。日志中的 UUID 使用标准连字符格式，64 位数只有一个 `0x`。失败标明 select/parse/register/attach 阶段；无可用卷显示 not found，但 `ext2_boot_status` 保留原始 Busy/NotFound。区间 Busy 也输出跳过诊断，不能覆盖更强的格式/I/O 错误。

`mount(inventory, policy, claims, out, covered)` 仅在尚未交付命名空间的静止启动阶段调用。covered=null 挂根，否则挂指定目录；context 与 MountRef 保活到启动结束。选择、解析、注册或挂接失败按逆序释放；不提供运行时卸载接口。已有新根时，旧隔离夹具跳过启用。

## 格式与只读边界

Linux creator、revision 0/1、1/2/4 KiB 块、合法 128..块大小的二次幂 inode 步长。按小端字段解码；校验块组、备份超级块/GDT/保留 GDT、bitmap、inode 表范围和重叠。数据与间接指针不能指向这些元数据区。未知/不支持的特性明确拒绝；允许 ext_attr、resize_inode、dir_index、filetype、sparse_super、large_file、btree_dir 的只读布局，journal/extents/64bit/meta_bg 等不准入。

按需读取 inode；load/forget 成对计数，forget 不分配、不阻塞、不访问设备。临时块缓冲在每次操作内独立持有；间接块只在本次操作中复用。直接及一二三级间接映射支持 u64 偏移，空洞清零，实际分配量来自 i_blocks × 512。跨块 I/O 失败保留已确认字节；上层沿用 VFS 的部分完成规则。单次最大 64 KiB，不用整文件缓存。

probe 只读并校验超级块；选中后挂载按块读取 GDT 并验证描述符/根目录。Group 每组 16 字节，挂载期间常驻；标准组大小的近 128 GiB 卷，4 KiB 块约 16 KiB 表，1 KiB 块约 256 KiB 表。每次读取按需申请最多 3 个独立间接块缓冲，目录另用 1 块；直接块读取不申请这些缓冲。探测使用 1 KiB 超级块缓冲，挂载期间另有一个 GDT 块缓冲。它们与后续 10.3 的 64 KiB 请求传输缓冲优化无关。

除根 inode 2 外，低于超级块 first_inode（revision 0 固定为 11）的编号返回 Corrupt。零链接数或非零删除时间同样拒绝。`chattr +c` 的 0x4 仅表示压缩意图，可照常读取；已压缩块 0x200、压缩错误 0x800、extents 和 inline-data 布局标志返回 NotSupported。

lookup 和 iterate 使用同一目录块扫描器。迭代在读块前扣除完整块的扫描预算；验证 rec_len、对齐、块边界、名称与 inode 范围；cookie 为磁盘字节位置，落在记录中间返回 Again。枚举跳过空槽及点目录项，旧格式返回 Unknown 类型，不逐项 stat。实际 HTree 目录按兼容线性布局读取，lookup 不受单页扫描预算限制。

软链接和设备/FIFO/socket 只识别，不跟随或读取。UID/GID 的高低位、07777 权限位、链接数与时间可读；不执行 Unix 权限或 ACL。外部 xattr 指针仅做范围校验，内容不修改。所有写回调为空，注册为 readonly，后端不调用 write/flush。

`ext2_boot_status`、`vfs_volume_claims`、`ext2_temporary_buffers`、`ext2_inode_pins` 为宿主只读观察符号，不是用户 ABI。另有 `vfs_live_nodes`（含加载中/预留节点）、`vfs_open_states`（含预留/关闭中状态）、u64 `vfs_mount_references`（挂载总引用数）。计数在实际申请/保活与物理释放处更新，不引入遍历或 I/O。占用计数在 Claims 登记/释放时更新。仅旧数据盘时为 1，挂上 ext2 后为 2，坏卷/歧义失败后回到 1；成功时挂载引用=2，失败时为 0，节点/打开状态/临时缓冲/inode pin 均为 0；根由挂载表保活，不常驻额外 NodeRef。

验收入口与真实镜像来源见 [ext2 开发验收](../tests/development/ext2/README.md)。
