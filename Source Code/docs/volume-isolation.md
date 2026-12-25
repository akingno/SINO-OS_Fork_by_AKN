# 私有卷隔离与受控后端验证

`tests/host/test-volume-isolation.js` 使用现有ShellBridge、QMP、guest-context和结果摘要工具验证原快照与新VFS不混用。它不调用persistence业务套件、不增加旧execute/command文件命令，不提供第二套产品Shell。卷范围和选择契约见 [block-device.md](block-device.md)、[volume-selection.md](volume-selection.md)。

## 固定夹具与启用边界

`vfs/test_fixture.cpp` 只在ShellBridge构建清单中编译，kernel和scheduler调用点也受同一条件保护；普通镜像没有相关符号、故障脚本或探针。ShellBridge也只有在IDE1/3存在完整固定标记的保护卷时才启用；默认旧数据盘+ISO不会启用。

私有格式在test_fixture.h固定：4096处44字节头（16字节magic、version、scenario、role、16字节UUID），8192处512字节固定范围数据。第一个扇区为零；这不是ext2或可写文件系统格式。保护卷提供限定的0–3场景，目标/保护角色分别报告不同UUID；所有介质访问仍经过真实Device/Volume、运行时选择器和只读probe接口，不在夹具复制范围换算或MBR解析。

成功选择后，固定BackendOps只提供根目录、sentinel文件、失败获取脚本和只读范围数据。它在新VFS独立根上注册，不挂到legacy的/home/user；不拥有可写工作区或保存操作。测试从真实walker解析/sentinel，再经read_at和有界卷读取实际磁盘字节，完整验证固定512字节。/failure的backend load释放临时分配后返回NoMemory，核心负责撤销失败节点/引用；这不等于页表OOM注入。

只读FILE通过正式OpenFile预留/绑定/发布接口保活；关闭后由原对象维护线剩余的同一MaintenanceBudget调用release_open_file_step。固定清理附件拥有257份真实堆缓冲，每个tick推进一份，便于在同一窗口验证其他用户线程和旧卷提交进展，不新建普通对象池、队列或私人预算。脚本的错误回调只把不应出现的内部不变量错误报告为VM失败，不冒充生产后端修复队列。

fixture工作只在用户首次派发后开始，按tick让出；hasWork只报告当前可推进的工作，不让主循环带待办HLT。每份释放和最后的登记/引用回收都在共享预算计费，整轮仍最多256单位。完成后原OpenFile、附件、backend节点/挂载及卷claim都释放，新命名空间恢复为空。只读C符号vfs_fixture_stats是64字节宿主观察，不是用户ABI、控制入口或任意节点命令。

既有probe.snx的 `/vfs-live` 模式仅做有界Yield并正常退出，用于确认分批释放期间Ring3继续派发；它不取得新卷能力。测试并发启动原fstest memory-save，确认新VFS仍保有资源时原接口的写入/Sync完成。挂载/释放脚本不改变原Object通知、进程完成或syscall语义。

## 真实私有VM验证

固定4个行为ID，总计5次私有启动；多次启动是这些行为的内部阶段，不重跑其他业务组。子阶段报告保留本阶段使用的同一行为ID，最终报告合并为4个唯一结果，保存各次启动、镜像和观察证据。

| 行为ID | 真实检查 |
| --- | --- |
| vfs.isolation.old-and-new | 原fstest通过现有接口写入/提交二进制数据，新VFS读取固定范围；用原私有盘克隆冷启动并再次读取，原seed未变 |
| vfs.isolation.protected-volumes | 新/保护卷来源与每次VM的私有副本都比较完整SHA256，包括零首扇区；绝不只检查标记或前若干字节 |
| vfs.isolation.bad-selection | 缺少目标、错误类型和用途冲突分别返回NotFound/Corrupt/Busy；同时把IDE0设为未知旧盘，防止旧路径回退认领新零头卷；所有私有镜像均保持不变 |
| vfs.isolation.fixture-lifetime | load失败无引用残留，真实分批释放和并发Ring3/旧提交进展；完成后缓冲/节点pin为零、mount/claim撤销，用户探针退出无新增Object引用 |

宿主允许QEMU写入新/保护卷的**私有副本**，新VFS视图本身只读；这样旧路径误写会被完整哈希发现，而非由QEMU只读限制遮挡。来源镜像从不直接交给可写VM，失败保留本轮全部镜像和日志，不换盘重试写入。

坏选择场景的IDE0是未知非空旧盘，使原storage进入RAM模式；若旧代码重新扫描其他槽位，会错误认领其中零首扇区的新/保护卷，哈希检查因此能发现回退破坏。保护卷使用不同UUID，不能仅凭IDE位置/镜像文件名成为根卷身份。

## 构建身份与命令

先预览，再准备本轮ShellBridge镜像，测试必须显式传目录：

```powershell
node 'Source Code/tests/host/test-volume-isolation.js' --list
.\regression.ps1 -BuildOnly
node 'Source Code/tests/host/test-volume-isolation.js' --build-dir 'Build Output/dev/runs/<本轮ShellBridge构建编号>'
.\test-summary.ps1 -ReportFile 'Build Output/dev/runs/vfs-isolation-<本轮>/isolation-report.json'
```

入口核对当前源码指纹、ISO/内嵌启动镜像哈希、ShellBridge探针清单，以及由符号快照objcopy得到的内核二进制哈希；每个VM沿用同一构建和匹配符号。共享运行器继续核对实际QMP的RAM/CPU、IDE后端id、文件路径和读写属性。结果/镜像/日志在Build Output，不自动查找旧构建，不修改构建记录来强行复用。

普通启动另用普通dev.ps1 -BuildOnly目录执行test-boot.js；核对普通kernel中不存在fixture符号。维护预算公共路径变化时加maintenance4；未改原storage不重复persistence。具体选测见 [TESTING.md](../tests/TESTING.md)。

## 验证范围

固定夹具验证真实卷访问和新旧路径隔离，不代表ext2格式、正式文件syscall或普通Shell接入。夹具与探针的启用限制、删除条件统一登记在 [开发设施登记](../tests/development/INDEX.md)。

只读 ext2 的真实 I/O 错误由 isolated 夹具的 `faultSectors` 接入 blkdebug，仅允许 1–8 个唯一、有效扇区的 read_aio/EIO 规则，不接受任意 QEMU 参数。配置在私有副本旁生成；QMP 核对完整 blkdebug 后端标识、容量、读写属性及配置字节，测试退出仍检查输入与副本完整哈希。默认 legacy/boot 卷不配置故障。
