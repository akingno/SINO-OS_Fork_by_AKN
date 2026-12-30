> 10.2 C 当前契约：生产仅 ext2/VFS v2；旧整文件 syscall、v1 SDK、RAM/SINODSK1/FAT12、reader/writer 路由、SCS2 op8 均已退役。实现、测试迁移及当前证据见 [C 核销记录](ext2-c-implementation.md)。下文提及旧实现的历史说明不再是可用接口。

# 运行时卷发现与身份选择

`src32/vfs/volume.h/cpp` 在 [有界块设备](block-device.md) 上提供主分区/裸卷发现、只读格式探测接口、唯一候选/UUID选择和区间归属。容量来自运行时Device；IDE位置和镜像文件名不是文件系统身份。本层不定义ext2结构、不格式化介质、不新增syscall或磁盘格式。

## 设计依据与接入

参考 [Linux MSDOS分区解析](https://github.com/torvalds/linux/blob/master/block/partitions/msdos.c) 的独立主分区边界、保护MBR/GPT及扩展分区识别，采用显式小端读取和完整布局预检。Linux兼容大量历史布局并可递归扩展分区；本层不移植该复杂度，相关设备布局直接NotSupported，不以“先找到一个”掩盖其他坏条目。分区类型只作布局信息，不是文件系统识别结果。

参考 [Linux ext-family超级块](https://github.com/torvalds/linux/blob/master/Documentation/filesystems/ext4/super.rst)的格式大小、UUID及修订/特性校验边界。ProbeInfo报告格式类型、容量和可选有效UUID；格式检查由probe实现负责。旧入口对1024+56处两字节标记的拒绝只防误初始化，不代表验证为ext2。

这些是内核内部接口，不增加固定用户 ABI。ext2 启动通过有界视图与运行时选卷获得数据卷；旧 storage 准入和快照已删除，未知镜像从不自动格式化。

## 布局发现

discover从完整只读设备视图读取LBA0，容量允许时读取LBA1的GPT标记。所有条目验证成功后才交付Layout，失败不修改输出，不执行probe或写入。首版最多4个ATA槽位，每设备最多4个主分区，不依赖镜像编译几何。

| 输入 | 结果 |
| --- | --- |
| 完整55aa签名及非空主分区表 | 验证boot标记0/80、非零type/start/count、设备容量范围以及所有条目互不重叠；交付起点/数量和原条目编号 |
| 损坏签名但分区条目区非零、半个签名、空的有签名表 | Corrupt；绝不回退裸盘 |
| 主分区越界/重叠/无效条目 | Corrupt；即使前一项可用也不发布部分布局 |
| 扩展分区05/0f/85、保护类型ee、LBA1为EFI PART | NotSupported；不尝试用主分区或裸盘绕过 |
| 无分区签名且446–509字节条目区全零 | 只有显式allow_raw才允许整设备视图；保守拒绝看似分区表的非零原始引导区 |
| 设备读取失败 | 保留错误，不当空白或裸盘处理 |

新路径从不因首扇区全零认定该设备可格式化，也不把0x83认定为ext2。未知介质由后端返回 `NotFound`。坏格式或不支持的已识别格式由后端返回对应错误，选择器按下述策略处理。

## 格式接口与选择

Probe.inspect接收强制只读的Volume，无法通过其write/flush修改介质，即使最后要求可写挂载。成功结果包含FilesystemKind、format_bytes、has_uuid和16字节Uuid。仅有已支持的Ext2类型、非零且扇区对齐的格式容量、容量不超出物理视图、以及has_uuid为真时非零UUID才合法，否则Corrupt；物理范围仍由设备/分区视图决定。has_uuid为假时UUID字节不参与身份比较，支持无可靠UUID的旧修订。

Policy由启动/挂载调用者提供，包含UniqueValidFilesystem或MatchUuid、期望UUID、allow_raw和readonly；只保存身份/访问策略，不存IDE位置、容量或分区长度。MatchUuid的全零期望输入为Invalid；相同内核按运行时设备边界选择，不按槽位/容量编译几何配置。

`UniqueValidFilesystem` 要求恰好一个有效候选，包括 `has_uuid` 为假的卷。`MatchUuid` 只计 `has_uuid` 为真且完整 UUID 等于目标的有效候选。多个符合当前策略的候选返回 `Exists`。指定 UUID 时，无关 UUID 重复不影响选择，设备身份重复仍返回 `Corrupt`。

| 发现或探测结果 | `UniqueValidFilesystem` | `MatchUuid` |
| --- | --- | --- |
| 不支持的设备布局（如 GPT、扩展分区）、策略禁止的裸卷 | 跳过 | 跳过 |
| 布局损坏或读取失败 | 返回错误 | 跳过整个设备 |
| `probe` 返回 `NotFound` | 跳过候选 | 跳过候选 |
| `probe` 返回 `Io`、`Corrupt`、`NotSupported`，或报告的格式信息不合法 | 返回错误 | 跳过该候选 |
| 其余错误（如探测时 `NoMemory`） | 返回错误 | 返回错误 |

没有匹配时，优先报告被跳过的 `Corrupt` 或 `Io`，其次报告 `NotSupported`。其余情况下，仅有区间被占用且没有候选进入 `probe` 时返回 `Busy`，否则返回 `NotFound`。成功时 `Selected.skipped` 按设备槽位记录略过的区间占用、布局或探测错误，`skip_reason` 记录该槽首个此类原因；后续 `Corrupt` 或 `Io` 优先于较早的 `NotSupported`。Busy 的记录优先级最低，不能覆盖 NotSupported、Corrupt 或 Io。一个设备上某个候选被略过时，同一设备已验证布局中的其他分区仍可匹配。

可选的 Probe.skipped 回调即时报告槽位与跳过原因，因此选卷失败、不发布 Selected 时也保留启动诊断；同一槽可报告多次，最终 skip_reason 仍按上述优先级归并。回调仅供诊断，不改变选择结果。

引导器仅在四个传统 IDE 位置中恰好一个完整首扇区匹配时交付 ATA 槽位，其余情况交付内存卷。内核先检验该盘完整 MBR 的边界和重叠，再按第一分区起点、类型、ext2 长度和交接 UUID 核对系统卷。同盘其他分区仍经过普通数据卷选择。详见 [布局和升级](boot-image.md)。

启动时 ext2 从只读根卷读取非零 UUID，并要求卷标为 `PAVO-SYSTEM`。数据卷探测和最终打开时都排除相同 UUID 和系统卷标，只有 `PAVO` 进入数据卷候选。完整比较 16 字节字段，后 12 字节必须全零。其他卷标不参与计数，挂载时不改标。多个候选拒绝使用，控制台列出候选所在的 IDE 槽位。UUID 是卷身份，复制镜像和修改卷标都可能保留它，不能用它证明文件内容相同。

宿主 check-data.ps1 从当前启动镜像读取系统 UUID，扫描完目标盘的分区后才允许修复。系统卷、同 UUID 副本、无卷标和其他卷标的卷不进入修复。旧卷标和无卷标的 ext2 仅在确认是个人数据卷、卸载、核验备份并检查文件系统后，才可单独用 e2label 设置 PAVO。见[迁移清单](../../Documentation/Stage-14.12-C.md)。SINODSK1 需要提取文件后写入新 ext2，不能直接修改卷标。

选择先枚举和验证全部设备/候选，再取得唯一结果的claim；失败不发布候选claim，不修改Selected。缺少probe回调时返回NotSupported，普通镜像已接入真实只读 ext2 后端。只读标记、UUID与格式大小的宿主脚本报告只验证接口，不代表真实ext2兼容性。

## 区间归属

Claims按设备本次启动身份和半开扇区区间检查，不按文件路径或格式容量检查。不同用途重叠，或任意一方可写的重叠，均Busy；同一用途的只读别名允许重叠，独立区间可各自读写。固定16份claim容纳16个VFS挂载，表满Limit。u64 token单调不回绕，失败不消耗token，释放清零；旧token不能释放复用槽位上的新归属。

runtime_claims 为挂载入口共享的归属表，不执行 I/O 或分配。后端持有 Selected.claim，回滚或卸载时显式释放，不允许绕过 claim 使用可写 Volume 副本。

Claims在当前单核非抢占的启动/挂载边界串行使用，不在IRQ中修改登记；增加可抢占挂载或异步设备之前须统一增加同步及设备失效处理，不能只给区间数组局部加锁后允许probe/发布之间失去一致性。

## 宿主镜像映射

tools/vm-volumes.js由开发运行器和共享Shell VM使用。standard profile 接受可选的数据盘 IDE0 和启动硬盘 PAVONIS.img（IDE2，bootindex=1，内核只读挂载系统卷），数据盘按 512 字节对齐及 JavaScript 安全整数上界检查；isolated必须显式选择，新夹具仅IDE1/3，可为其他512字节对齐、安全整数范围内大小，且须明确readonly。拒绝重复文件（含同一文件身份）、重复/保留槽位、错误大小/属性；不探测文件系统、不初始化新镜像。

共享shell.run的volumeProfile/extraVolumes参数仅用于显式隔离入口；每个新夹具先COPYFILE_EXCL复制到本轮私有目录，之后才挂载，不直接将来源镜像交给可写VM。正常持久化套件保持原profile，同一构建可以用于不同大小/槽位的夹具。

每个QEMU后端有与IDE位置对应的显式id，query-block按id、真实文件路径及只读属性核对。开发verification.json和共享shell-report.json保存经核对的volumeMap；独立发行器无需Node，保持相同固定映射/大小检查并在Data/volume-map.json记录启动配置，不冒充实时QMP验证。映射证据不是UUID或格式身份，不能替代客户机probe选择。

## 验证

稳定专项 `selection` 4 项直接编译 `volume.cpp` 和 `block_device.cpp`，覆盖相邻主分区、重叠拒绝、两种选卷策略及跳过诊断，并调用真实 VM 映射助手。命令见 [专项说明](../tests/host/vfs/README.md)。旧来源/范围适配追加 `persistence` 4 项，VM 身份入口追加 `vm-config` 4 项，按 [模块指南](../tests/TESTING.md) 预览和读取精确摘要。

独立 [isolation专项](volume-isolation.md)在真实私有VM验证整卷哈希、旧提交/冷恢复、错误选卷及资源寿命；固定范围数据和脚本probe不代表ext2格式验收。
