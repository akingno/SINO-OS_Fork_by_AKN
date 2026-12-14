# 运行时卷发现与身份选择

`src32/vfs/volume.h/cpp` 在 [有界块设备](block-device.md) 上提供主分区/裸卷发现、只读格式探测接口、唯一候选/UUID选择和区间归属。容量来自运行时Device；IDE位置和镜像文件名不是文件系统身份。本层不定义ext2结构、不格式化介质、不新增syscall或磁盘格式。

## 设计依据与接入

参考 [Linux MSDOS分区解析](https://github.com/torvalds/linux/blob/master/block/partitions/msdos.c) 的独立主分区边界、保护MBR/GPT及扩展分区识别，采用显式小端读取和完整布局预检。Linux兼容大量历史布局并可递归扩展分区；本层不移植该复杂度，相关设备布局直接NotSupported，不以“先找到一个”掩盖其他坏条目。分区类型只作布局信息，不是文件系统识别结果。

参考 [Linux ext-family超级块](https://github.com/torvalds/linux/blob/master/Documentation/filesystems/ext4/super.rst) 的独立格式大小/UUID字段与版本/特性校验边界。本阶段只定义ProbeInfo和选择规则；10.1在fs/ext2后端实现真实超级块、UUID有效性、修订及特性检查。旧入口对1024+56处两字节标记的拒绝只防止误初始化，不代表该卷被验证为ext2。

接口都是可调整的内核内部实现，不增加固定用户ABI。长期正式调用者是10.1的ext2发现/挂载，随后10.2的可写根卷；9.4 C通过现有ShellBridge受控自检验证新旧卷隔离。现在storage.cpp已实际调用旧准入并使用有界视图完成原读/写/flush，不再按BIOS位置/签名扫描其他磁盘。10.2删除该旧准入、固定槽位和blank初始化；不为旧快照增加长期格式化工具或用途配置表。

## 布局发现

discover从完整只读设备视图读取LBA0，容量允许时读取LBA1的GPT标记。所有条目验证成功后才交付Layout，失败不修改输出，不执行probe或写入。首版最多4个ATA槽位，每设备最多4个主分区，不依赖镜像编译几何。

| 输入 | 结果 |
| --- | --- |
| 完整55aa签名及非空主分区表 | 验证boot标记0/80、非零type/start/count、设备/LBA28范围以及所有条目互不重叠；交付起点/数量和原条目编号 |
| 损坏签名但分区条目区非零、半个签名、空的有签名表 | Corrupt；绝不回退裸盘 |
| 主分区越界/重叠/无效条目 | Corrupt；即使前一项可用也不发布部分布局 |
| 扩展分区05/0f/85、保护类型ee、LBA1为EFI PART | NotSupported；不尝试用主分区或裸盘绕过 |
| 无分区签名且446–509字节条目区全零 | 只有显式allow_raw才允许整设备视图；保守拒绝看似分区表的非零原始引导区 |
| 设备读取失败 | 保留错误，不当空白或裸盘处理 |

新路径从不因首扇区全零认定该设备可格式化，也不把0x83认定为ext2。未知介质由后端返回NotFound；坏格式或不支持的已识别格式返回明确错误，不自动改用另一块盘。

## 格式接口与选择

Probe.inspect接收强制只读的Volume，无法通过其write/flush修改介质，即使最后要求可写挂载。成功结果包含FilesystemKind、format_bytes、has_uuid和16字节Uuid。仅有已支持的Ext2类型、非零且扇区对齐的格式容量、容量不超出物理视图、以及has_uuid为真时非零UUID才合法，否则Corrupt；物理范围仍由设备/分区视图决定。has_uuid为假时UUID字节不参与身份比较，支持无可靠UUID的旧修订。

Policy由启动/挂载调用者提供，包含UniqueValidFilesystem或MatchUuid、期望UUID、allow_raw和readonly；只保存所需身份/访问策略，不存IDE位置、容量或分区长度。MatchUuid的全零期望输入为Invalid。当前没有通用引导命令行；10.1启动调用者将镜像策略中的可选期望UUID放入此Policy即可，不能为不同槽位/容量编译几何配置。

UniqueValidFilesystem要求恰好一个有效候选，包括has_uuid为假的候选。MatchUuid只计有效且has_uuid为真、完整UUID相等的候选；可在多个不同UUID的有效文件系统中精确选择。任意两个可用候选报告重复有效UUID均为Exists，即使不是目标UUID；多个匹配也为Exists，不取第一个。无匹配为NotFound；仅有区间被占用、没有候选进入probe时为Busy。其他布局/设备/probe错误立即终止，不转成NotFound或隐式回退。

选择先枚举和验证全部设备/候选，再取得唯一结果的claim；失败不发布候选claim，不修改Selected。缺少probe回调时返回NotSupported，当前不会向普通镜像注入一个假的ext2后端。只读标记、UUID与格式大小的宿主脚本报告只验证接口，不代表真实ext2兼容性。

## 区间归属

Claims按设备本次启动身份和半开扇区区间检查，不按文件路径或格式容量检查。不同用途重叠，或任意一方可写的重叠，均Busy；同一用途的只读别名允许重叠，独立区间可各自读写。固定17份claim容纳16个新VFS挂载和过渡快照，表满Limit。u64 token单调不回绕，失败不消耗token，释放清零；旧token不能释放复用槽位上的新归属。

runtime_claims是storage与新挂载入口共享的实例，不执行I/O或分配。LegacySnapshot先登记再读其快照头；格式准入失败立即释放。storage初始化后若后续设备失败仍保守持有其区间，防止新路径认领可能已被触碰的卷。选择器会跳过已被旧快照占用的候选，不调用其格式probe；因此即使新根禁止裸卷，也可与已占用的旧裸卷并存。挂载成功后由后端保有Selected.claim，初始化回滚/卸载时显式释放；不能只保留一个无claim的可写Volume副本去调用设备。

Claims在当前单核非抢占的启动/挂载边界串行使用，不在IRQ中修改登记；增加可抢占挂载或异步设备之前须统一增加同步及设备失效处理，不能只给区间数组局部加锁后允许probe/发布之间失去一致性。

## 过渡旧入口

旧准入只查询IDE0，不枚举/读取IDE1/2/3。它接受现有SINODSK1裸卷、受控的小空白裸盘（原65536扇区上限仍在），或恰好一个type7f且起点至少2048的有效旧主分区；快照视图至少16392扇区。首头必须已知或全零，读取失败、其他/混合分区布局、GPT/扩展布局、ext-family标记均拒绝，失败不初始化。普通工具仍只为IDE0创建16MiB旧私有/开发盘；此例外不适用于新VFS。

storage保留原双bank、CRC、提交/恢复和用户接口，实际单扇区访问统一换算为快照视图内偏移；不会越过已选分区。新核心不挂入旧/home/user，也不通过旧storage保存。

## 宿主镜像映射

tools/vm-volumes.js由开发运行器和共享Shell VM使用。legacy profile只接受原16MiB数据盘IDE0和只读ISO IDE2；isolated必须显式选择，新夹具仅IDE1/3，可为其他512字节对齐、LBA28范围内大小，且须明确readonly。拒绝重复文件（含同一文件身份）、重复/保留槽位、错误大小/属性；不探测文件系统、不初始化新镜像。

共享shell.run的volumeProfile/extraVolumes参数仅用于显式隔离入口；每个新夹具先COPYFILE_EXCL复制到本轮私有目录，之后才挂载，不直接将来源镜像交给可写VM。正常持久化套件保持原profile，同一构建可以用于不同大小/槽位的夹具。

每个QEMU后端有与IDE位置对应的显式id，query-block按id、真实文件路径及只读属性核对。开发verification.json和共享shell-report.json保存经核对的volumeMap；独立发行器无需Node，保持相同固定映射/大小检查并在Data/volume-map.json记录启动配置，不冒充实时QMP验证。映射证据不是UUID或格式身份，不能替代客户机probe选择。

## 验证

开发专项selection4项直接编译volume.cpp/block_device.cpp，并调用真实VM映射助手，命令见 [专项说明](../tests/development/vfs/boundary/README.md)。旧来源/范围适配追加persistence4，VM身份入口追加vm-config4，按 [模块指南](../tests/TESTING.md) 预览和读取精确摘要；不自动全跑旧41项基础设施或VFS各组。

9.4 C用同一受控构建在真实私有VM验证新/保护卷完整哈希和旧提交/恢复；10.1再用真正ext2镜像验证后端与UUID。当前宿主probe脚本和映射断言不替代这两类验收。
