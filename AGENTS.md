# Pavonis OS 开发总纲

本约定适用于整个仓库。Pavonis OS 是 32 位 x86 BIOS 系统，使用文字控制台。

1. 编辑前先看 `git status -sb` 和 `git log -1 --oneline`，保留已有改动。
2. 在下表选一个主模块，打开对应指南，按任务定位文档、源码和测试。无需先扫描全仓或通读其他模块。
3. 只有改动跨越接口、证据不足或验证失败时，才沿调用链补读相关部分。例如修改 Buddy 分配器只看内存管理。修改文件页缓存从页缓存开始，涉及页归属看 MM，涉及截断失效看 VFS。
4. 多个 AI 分工时说明负责的文件和接口。修改共享接口前核对调用者和并行改动，交接时列出实际验证及未覆盖部分。

[源码目录](Source%20Code/README.md) 中的 `Source Code/` 是唯一开发源码目录。[技术文档索引](Source%20Code/docs/README.md) 按契约分类。`Documentation/` 存放项目资料，`Build Output/` 不提交，`akn_learning/` 为本地参考。

## 构建输出

按[开发说明](Documentation/Development.md#build-output)和[清理说明](Source%20Code/tools/output-guide.md)管理 `Build Output/`。构建、专项及有构建归属的日志写入 `dev/runs/<本轮编号>/`。无构建归属的审计、临时实验、IDE 导出和日志先运行 `node "Source Code/tools/output.js" temp <任务名>`，只写到返回的独立目录。复制实验源码时按需选文件，排除 .git、Build Output 和共享中间目录，不把仓库递归复制到自身。禁止在输出根或 dev 直接散放文件。

日常仅考虑已结束且无引用的 `dev/runs/` 子目录及已收尾的 `temp/` 任务。保留 `dev/data-ext2.img`、`dev/backups/`、`dev/build.lock`、`dev/current-run.json`、`hardware/`、`archive/`、`release/`。部署前按精确构建 ID 归档并校验，失败保留原轮次。不得按时间或“删”前缀自动清理。

## 模块导航

| 开发指南 | 适用任务 |
| --- | --- |
| [内存管理](Documentation/Modules/mm.md) | 物理页、Buddy、slab、堆、页表、VMA、匿名内存与回收 |
| [文件页缓存](Documentation/Modules/cache.md) | 文件页归属、读写一致性、淘汰、压力与性能测量 |
| [进程、线程与调度](Documentation/Modules/task.md) | 进程创建、调度、等待、完成、终止与清理 |
| [同步与中断](Documentation/Modules/sync.md) | IRQ 屏蔽、互斥锁、睡眠与设备唤醒 |
| [系统调用与权限](Documentation/Modules/abi.md) | 系统调用编号、对象句柄、能力、ABI 与阻塞语义 |
| [用户 SDK 与应用构建](Documentation/Modules/sdk.md) | Pavonis ELF32、XQTB、加载器、用户堆与运行库 |
| [VFS 与文件接口](Documentation/Modules/vfs.md) | 路径、挂载、授权、打开对象、文件与目录 v2、发布和回收 |
| [ext2 文件系统](Documentation/Modules/ext2.md) | 系统卷、文件系统格式、挂载、写入顺序、提交与故障恢复 |
| [块设备、磁盘与选卷](Documentation/Modules/storage.md) | ATA PIO、卷边界、MBR、UUID 和数据卷选择 |
| [引导、构建与发行](Documentation/Modules/boot.md) | BIOS、Loader、内核初始化、镜像布局与发布工具 |
| [控制台、终端与键盘](Documentation/Modules/terminal.md) | PS/2、VGA、文本会话、前台组、输入与渲染 |
| [管道与标准流](Documentation/Modules/streams.md) | 管道端点、短读写、阻塞、重定向和有限 CLI |
| [PavoShell 与命令工具](Documentation/Modules/shell.md) | pvsh、gcmd、解析、执行、作业、补全与配色 |
| [全屏编辑器](Documentation/Modules/editor.md) | edit、文档模型、撤销、保存与前台恢复 |
| [时钟与时间](Documentation/Modules/rtc.md) | RTC、IRQ0、系统时间与计时命令 |
| [网络](Documentation/Modules/net.md) | 回环、网络轮询与用户态接口 |
| [日志与故障回溯](Documentation/Modules/logs.md) | klog、Panic、串口日志和符号解析 |
| [HP 真机操作](Documentation/Modules/hp.md) | HP 6730b、串口、Windows 命令与文件传输、恢复介质 |
| [测试框架与宿主工具](Documentation/Modules/testing.md) | QEMU、QMP、测试注册、报告和临时用例 |

HP Compaq 6730b 的 SSD 长期保留远程开发版。日常开发不换装普通版。操作真机前先读 [Windows 操作手册](Documentation/Serial-Remote.md)。

## 当前测试约定

日常验收范围：启动、严格进程、文件与持久化、流与会话、Shell。文字控制台专项允许仅针对其 PS/2 输入发送 QMP 按键并读取 VGA 文字内存。键盘扫描码、终端和编辑器的宿主逻辑测试保留。

每个开发步骤只自动运行与改动直接相关的命令和接口测试，合计最多 50 项（含选跑的旧用例）。每个专项的自动验收可执行最多 20 个相关用例。运行前确认用例数，成功只通过摘要脚本查看结果，失败才查看对应日志片段。统一回归用 `test-summary.ps1 -RunDirectory <本轮目录>`，独立专项用 `test-summary.ps1 -ReportFile <本次精确JSON路径>`；不自动猜测报告或把旧摘要当作当前验收。

**AI 选测必须先读 [模块 → 测试命令指南](Source%20Code/tests/TESTING.md)，只匹配本次模块及追加条件。** 不逐个查阅所有测试，不因修改 task/process.cpp 等共享文件就全跑关联模块。完整目录仅在指南没有对应项、需要明确追加或用户要求列举时查阅。

- 运行前说明模块、命令、选择原因和用例数；统一入口用同一选择加 `-List` 预览。重复/重叠选择自动去重；漏跑、重跑或额外 ID 不能通过。
- 通过后停止。仅因新的修改、失败或明确的未验证影响扩大或重跑；50/20 是上限，不是目标。测试器检查仅在测试框架变化时运行，纯文档/目录说明修改不启动系统回归。
- `-Full` 仅供用户显式全量验收，AI 不以此绕过本步限制。压力和全量 core 不自动追加。同一轮共用构建与摘要；源码/测试身份变化后遵守重建检查，不强行复用旧镜像。

新增、修改或收尾测试时查[测试框架指南](Documentation/Modules/testing.md)，同步更新选测指南。临时用例在 [开发测试登记表](Source%20Code/tests/development/INDEX.md) 登记并收尾。

## Linux 1.0 离线参考

需要参考 Linux 1.0 时，优先读本地 [中文索引](akn_learning/reference/Linux1.0/README.md)，再查 `akn_learning/reference/Linux1.0/linux/` 下的原版源码与随包文档。该目录被 Git 忽略，搜索示例为 `rg --no-ignore -n 'do_execve' 'akn_learning/reference/Linux1.0/linux'`。缺少解压目录时先查同级 `archive/` 的原包。仅在本地资料缺失、无法解答或用户明确要求联网时再上网查找，避免重复下载。

## 设计检查

新增机制或修改接口时，方案先回答下列五项再实现；审计按同样五项检查。

- 防止简化实现：不为了先做出当前功能而写以后要推翻重写的机制，“目前用不到”不是理由。方案写明每个上限由什么决定、提高时要改哪里；改个数字还不够、要重写整个机制的，就是简化实现，例如按最多 8 个进程、64 MB 内存写死的设计。以后别的功能也要用的部分，先做成公共接口，例如先做通用终端接口，再做编辑器。确实要简化时，动手前告诉用户缺什么、以后要重写什么，由用户决定。
- 前人做法：先查 Linux、xv6、BSD、Windows NT、SerenityOS 等如何解决同类问题，写明参考的具体机制、已知缺陷，以及采纳、改造或不采纳的理由。已有成熟方案的问题不从零设计。
- 单向门：系统调用语义与返回约定、ELF 头和 Pavonis Note、用户地址布局、PID/TID/句柄编码、ABI 结构和磁盘格式一经依赖难以更改，对照后续 2–3 个阶段检查是否掣肘。
- 迁移收尾：在新机制所在阶段迁移全部旧调用者并删除旧路径，不新增与旧入口并存的替代入口。兼容回退只为确实独立发布、仍需支持的旧版本保留。
- 真实调用者：面向应用的新机制写明正式路径上的调用者；暂时没有时写明接入的具体阶段，不以"有需求再接入"收尾。测试注入等专用设施除外；构建后从不运行的探针删除。

## 新代码约定

新增实现使用 freestanding C++17、显式底层类型的 enum class，优先 namespace 与职责明确的成员函数。控制语句均带 `{}`；C ABI/汇编边界使用 extern "C"，内部保持 C++ 链接。禁止异常、RTTI、STL、宿主运行库及隐式动态初始化；局部 RAII 只能用于不分配、不阻塞的资源管理。task/internal.h 仅供 task 实现，跨模块使用 task/task.h。

## 提交与推送

仅在用户明确要求时 push，并核对目标：origin 是 AKN fork，upstream 是原项目。结束时报告实际验证结果；修改入口、限制或测试命令时同步更新对应模块指南，涉及全局规则或模块导航时更新此页。
