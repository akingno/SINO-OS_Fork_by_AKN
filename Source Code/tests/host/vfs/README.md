# VFS 宿主专项

直接编译正式VFS、块设备/卷选择、SDK及用户助手中本组所需单元，替换宿主分配器、脚本后端、用户内存/Object适配器和协作同步适配器；不复刻核心行为，不验证真实页表OOM、ext2格式或硬件掉电恢复。十三组60项显式选测，独立私有VM隔离另有4项，不加入统一core。

| 选择 | 数量 | 固定 ID 与覆盖 |
| --- | ---: | --- |
| reclaim | 5 | `vfs.reclaim.*`：预留任务归属、完成/登记竞争、错误移交与预算、同卷互斥、OpenFile 最后引用和 fence 等待；test-reclaim.cpp。实际 Object 队列与工作线程由 process 的开机契约断言另验。 |
| concurrency | 12 | `vfs.concurrency.*`：同 key 加载唯一、加载失败后接续、重复发布/确认、跨目录卷提交、拓扑交错、锁等待取消及加载者退出；新增保存期间读、独立路径、非排他创建、已删除目录、固定种子混合操作和共享 Stage；同节点 append 和部分 I/O 也在组内验证。`test-concurrency.cpp` |
| reference | 6 | `vfs.reference.*`：别名、寿命、失败、耗尽、观察交接、冲突；test-references.cpp |
| path | 4 | `vfs.path.*`：分量、挂载、原始字节名称、失败/循环/深度；test-paths.cpp |
| range | 6 | `vfs.range.*`：大偏移、范围、错误、命名空间修改与发布后的版本推进、发布后拒绝追加、打开目标。`test-ranges.cpp` |
| authority | 3 | `vfs.authority.*`：单用户/元数据、目录边界/委派、可信来源与权限分层；test-authority.cpp |
| prepare | 3 | `vfs.prepare.*`：逐段准备故障、重试重验、非法范围/重叠/错误输出；test-prepare.cpp |
| cleanup | 3 | `vfs.cleanup.*`：逻辑关闭与共享打开内容、缓冲分批释放、只剩一个预算单位时保留引用、预留失败及错误交接。`test-cleanup.cpp` |
| dirabi | 3 | `vfs.dirabi.*`：40/24 字节及 i386 布局、安全解码、每页一次回调及 64 KiB 扫描预算、安全前缀与跨页续读。`test-dirabi.cpp` |
| sdk | 5 | `vfs.sdk.*`：版本/大小、名称/路径、u64 范围、部分传输与续传、身份、Stage 发布和历史确认、目录整卷提交与错误结果。`test-sdk.cpp` |
| client | 3 | `vfs.client.*`：原名与显示/引用、跨128项补全、缓冲复用、失败原子性和原始路径；test-client.cpp |
| block | 3 | `vfs.block.*`：几何/字节范围、LBA28/对齐/批次、只读及部分传输；test-block.cpp，生产fs/block_device.cpp |
| selection | 4 | `vfs.selection.*`：MBR 相邻/重叠主分区、裸卷、区间归属、旧槽位/格式拒绝、UUID 匹配与诊断、格式大小及宿主映射。`test-selection.cpp`、生产 `volume`/`block_device` 及 `volume-tool-checks.js` |

目录坏头、记录损坏、扫描预算和Again重试边界集中在dirabi；sdk覆盖文件codec、原生SDK封装和目录调用链往返。ABI布局以生产头断言及对应i386编译探针检查，不在宿主行为用例重复断言结构大小。

从仓库根目录 PowerShell 执行，必须显式选择一组：

```powershell
$env:SINO_TOOLCHAIN = Split-Path -Parent (Get-Command gcc).Source
node 'Source Code/tests/host/test-vfs.js' range --list
node 'Source Code/tests/host/test-vfs.js' range
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/<本次vfs-range目录>/range-report.json'
```

其他组的预览和执行只需替换组名。驱动以 GCC C++17、`-Wall -Wextra -Werror` 编译本组及正式核心；dirabi/sdk/client 另先以 `-m32 -march=i386 -ffreestanding` 编译生产头/真实 SDK 调用。无需 ISO、QEMU 或数据盘，不隐式执行其他组。产物为 `Build Output/dev/runs/vfs-<group>-*/vfs.exe`、build.log、output.log 和 `<group>-report.json`，失败另写 failure.log。成功只看本次精确报告的摘要，失败才看对应日志。request-support.h 共享 prepare/cleanup 夹具；range-support.h 共享 sparse 后端与分配器，sdk-support.h 共享 SDK/client 的地址映射和实际 OpenFile 适配，套件不相互调用。

范围组的内部断言包括超过 4 GiB 的 sparse 文件、64 KiB 单次上限、零长度与溢出、EOF/短读/洞/错误/超量返回、部分修改版本、创建结果预留与无后置分配、跨挂载/目录保护、UID/GID/mode 继承、旧硬链接与读句柄、观察冲突、发布 I/O 后可见性和 commit 失败/重试/历史确认。脚本后端的最后 forget 只登记预备清理任务，显式 drain 才完成清理，避免把隐式磁盘销毁当成合法 release。

cleanup 直接使用 OpenFile 的 ReservedOpen/RequestBinding 驱动同一 execute_request，关闭后不能取得有效借用或晚发布。513 份实际分配缓冲在扣除其他维护工作后的同一预算分多轮释放，检查真实 Unmap/Reference 计费、无关闭时分配/设备调用、错误只尝试一次、延后交接时的引用保活、后端待检查记录保留节点/挂载和无进度适配器的有限失败。测试驱动显式调用step，不引入生产队列。

按 [模块指南](../../TESTING.md) 选择。只改范围分派默认 range 6 项；引用/后端契约变化加 reference 6 项，命名空间修改检查变化加 path 4 项。只改打开内容默认 cleanup 3，实际结果预留/借用适配变化加 prepare 3。已有授权委派变化才追加 authority。新增内核单元做 BuildOnly，仅进入启动初始化时追加普通启动；不因新核心而运行旧 files/persistence。宿主适配器不能代替真实用户内存和设备调用路径的验收。

文件客户端的默认选择是 client 3 项，SDK 传输/共享夹具变化加 sdk 5，目录格式变化加 dirabi 3；不因共享头就执行全部组。client 使用真实 Shell 分词器核对引用往返，目录扫描不逐项 stat，明确请求详细元数据时才 open/stat/close；末尾第141项改变共同前缀，重复 Tab 不增加堆分配，失败不发布半份补全、不污染编辑行或 cwd。助手契约见 [fs-client.md](../../../docs/fs-client.md)。

block/selection无需ISO；旧卷来源变化另按模块指南加persistence4，VM映射/helper变化加vm-config4。真实多盘隔离使用 `node 'Source Code/tests/host/test-volume-isolation.js' --list` 和 `--build-dir '<本轮ShellBridge目录>'`，4个固定行为ID在5次私有VM启动中验证保存/冷恢复、完整卷哈希、3类拒绝和资源寿命，内含阶段在最终报告合并，不调用persistence业务套件。普通启动单独用普通BuildOnly目录跑boot1。固定夹具的启用限制和资源所有权见 [卷隔离契约](../../../docs/volume-isolation.md)。

同步适配器 `synchronization.cpp` 在一个宿主线程上用 Windows Fiber 实现可控交错，与生产内核不可抢占、显式睡眠的边界一致；生产构建使用现有 Mutex/WaitQueue。测试调度有固定轮数死锁断言。新增并发组不代表真实 IRQ 或 uaccess 集成验收。

路径遍历按沿途目录移动版本重验并在核心最多尝试 8 次，耗尽才返回 Again；无关目录移动不失败。覆盖 40 次睡眠改名中的无关路径、祖先移出 Beneath、版本耗尽、后端注册和挂载睡眠交错。不能重放已经执行的修改。host Mutex 使用 FIFO 直接交接，取消已获交接者会继续传递所有权，与生产语义一致。固定种子混合 11 种操作共 2500 次，共享 Stage 六种操作共 400 次，另有私有 Stage 竞争发布 400 次，不自动追加大规模压力运行。

脚本后端按 inode/目录登记活动读者与写者，在真实回调睡眠点断言必要的排他性；不同目录允许并行，整卷修改/提交仍须串行。覆盖读取、写入、追加、截断、stat、枚举、创建、删除、改名、发布及提交，不能将这组覆盖解释为每一把锁的独立删除试验都已执行。
