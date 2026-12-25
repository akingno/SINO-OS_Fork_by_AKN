# ext2 10.1 A–C 验收

仓库根目录执行，先预览同一分组：

```powershell
node 'Source Code/tests/host/test-ext2.js' read --list
node 'Source Code/tests/host/test-ext2.js' read
node 'Source Code/tests/host/test-ext2.js' reject --list
node 'Source Code/tests/host/test-ext2.js' reject
node 'Source Code/tests/development/ext2/vm.js' mount --list
node 'Source Code/tests/development/ext2/vm.js' mount '<ShellBridge 构建目录>'
```

宿主读取与拒绝覆盖已长期归 [稳定后端专项](../../host/ext2/README.md)。

VM 的 `mount`、`slot3`、`bad`、`unsupported`、`rollback`、`ambiguous` 各 1 项；额外 `uuid` 1 项只用于设置 `SINO_EXT2_UUID=12345678-1234-5678-9abc-123456789abc` 的独立构建，目标 ext2 与真实 ext4 同时接入。每组以 `--list` 替换构建目录预览。共享 specialty/regression-vm/shell-test 负责私有卷、QMP 身份和退出；原始输入及私有副本均校验完整哈希，QEMU 没有只读锁掩盖后端误写。

普通启动：`test-boot.js <普通构建目录>` 1 项；带 ext2 用 `--ext2 'Source Code/tests/fixtures/ext2/ext2-4096.img.gz'`，另 1 项（预览 `--list --ext2`）。两种构建检查实际回调的栈预算及装载上限；追加 selection 4、isolation 4。A 阶段原始验收为 39 项及独立 UUID 启动 1 项；当前选择按 TESTING.md 和实际分组预览，不沿用历史总数。

成功只读本次精确报告：`test-summary.ps1 -ReportFile <JSON>`。宿主后端已提升为稳定入口，VM 专项留到 10.2 C；B/C 验收见下文。

生成工具、Linux 清单和证据说明见 [长期样本](../../fixtures/ext2/README.md#生成和清单)。

## B 的真实 Ring 3 验收

`node 'Source Code/tests/development/ext2/ring3.js' <ext2-4096/ext2-1024/ext2-2048/rev0> <ShellBridge 构建目录>`；以 `--list` 替换构建目录预览，依次为 8/2/2/1 项。ext2qa.snx 仅打包进 ShellBridge，caps=0，使用正式文件 syscall 和 SDK。常规文件属性/内容与 Debian 清单及 sha256sum 比对；目录用 65536/288 字节缓冲，比较原始名称、类型、inode 的集合摘要；revision 0 必须返回 Unknown。宽偏移覆盖每级间接边界、4 GiB 以及空洞。

4096 组还覆盖 v1/v2 归属拒绝、双向跨归属改名、只读修改拒绝、无 COMMIT/带 COMMIT 两种目录提交（设备命令计数不增加）、真实 ProcessCreate 委派、越界拒绝与同时打开的硬链接身份。每次正常完成都经过现有进程清理；新 HELLO 释放会话根目录后，打开状态、节点、临时缓冲及 inode pin 回到零，挂载引用仍为 2；全局 Object 引用数和活槽数回到启动基线。所有镜像输入与私有副本做完整哈希校验。

SCS2 op8 显式请求根目录权利，并通过现有启动结构单独交付 legacy /boot 的执行/委派目录，以便探针启动受限子进程；普通读取用 READ|LOOKUP|ENUM|DELEGATE，修改/COMMIT 拒绝测试另请求权利。取得根目录由可睡眠内核线程执行，控制包收到 Again 时仅重试尚未启动的请求。主循环不读取 ext2。C 的用户页 OOM、blkdebug 和取消注入不在本组。

B 修正覆盖：4096 组新增 close-flight（读取/目录/深路径轮换 24 轮）和 output-flight（解除映射/改只读交替 16 轮）。每轮准备后给出日志标记，宿主设置现有单次 ATA 延迟，并核对实际进入延迟等待；客户机确认操作未完成时关闭句柄或撤回输出。关闭后立即打开 7 个文件并核对身份。分流用例含跨页路径、200 次失败打开不消耗 cookie；委派含无 DELEGATE 和越权拒绝。continuous 每个 512 字节扇区带递增编号，fsck 证据重生成前清空，脚本固定 LF。

## C 的真实故障验收

`faults.js memory <ShellBridge目录>` 2 项（文件/目录各含匿名页、页表单次失败与非可信同名副本）；`faults.js cleanup <目录>` 2 项（退出/取消）；`io.js <目录>` 2 项（文件/目录真实读错）；`vm.js bad/unsupported/rollback <目录>` 各 1 项。命令前缀均为 `node 'Source Code/tests/development/ext2/<脚本>'`，以 `--list` 替换目录预览。C 共 9 个 ID，bad 复用 A 的选卷诊断用例，rollback 验证已持有卷 claim 后解析失败的回滚，不重复计数。

文件故障位于 continuous 第一块第二个扇区，目录故障位于 indexed 的第二个叶块。`tests/fixtures/ext2/ext2-4096-blocks.txt` 来自 WSL Debian 的 debugfs blocks，生成脚本随镜像重建它；宿主用原始目录块独立计算期望记录集合。QEMU blkdebug 真实 EIO、ATA 错误计数、准确前缀与后续错误共同作证，不用内核伪造返回值。退出测试核对 5 个完整 TID 的实际等待队列、终止后延迟完成、无关进程进展和资源基线。普通构建不带注入门控或线程观察布局。

宿主实现已移至 `tests/host/ext2/`；稳定入口 `tests/host/test-ext2.js` 保留 read/reject 分组及原 25 个 ID。镜像和生成工具已移至 `tests/fixtures/ext2/`，不随临时探针删除。原 A/B 记录中的旧路径仅描述当时执行位置。

C 审计补强：memory 核对 MEM request 页地址等于探针公布的输出缓冲；cleanup 核对终止后仅设备线程仍等待、再次运行无关进程、等待期间与资源释放后 idleHalts 均增长；异常清理保留最初失败原因。
