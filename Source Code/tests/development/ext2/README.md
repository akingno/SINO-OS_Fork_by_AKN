# ext2 10.1 A/B 开发验收

仓库根目录执行，先预览同一分组：

```powershell
node 'Source Code/tests/development/ext2/host.js' read --list
node 'Source Code/tests/development/ext2/host.js' read
node 'Source Code/tests/development/ext2/host.js' reject --list
node 'Source Code/tests/development/ext2/host.js' reject
node 'Source Code/tests/development/ext2/vm.js' mount --list
node 'Source Code/tests/development/ext2/vm.js' mount '<ShellBridge 构建目录>'
```

宿主分为读取 16 项、拒绝与回滚 9 项。直接编译生产 ext2/VFS/块设备/选卷代码，只替换分配器和磁盘传输。每个目录用 64 KiB 与 288 字节缓冲枚举，与 Linux 清单逐项核对名称原始字节、类型、inode；再核对整棵树的属性和常规文件 SHA256。5 GiB 稀疏文件单独验证映射边界，不遍历全部空洞。

拒绝组逐位验证三个特性字，覆盖 inode 状态、所有元数据区域的非法指针、目录错误前缀和 UUID 跳过诊断。挂载的分配及读盘逐次失败后，必须能重新取得整卷可写 claim；同用途只读挂载重试不作为释放证明。读取组还检查间接块读取次数、目录扫描预算、近 128 GiB 卷末尾数据以及子目录挂载/父路径/逆序卸载。

VM 的 `mount`、`slot3`、`bad`、`ambiguous` 各 1 项；额外 `uuid` 1 项只用于设置 `SINO_EXT2_UUID=12345678-1234-5678-9abc-123456789abc` 的独立构建，目标 ext2 与真实 ext4 同时接入。每组以 `--list` 替换构建目录预览。共享 specialty/regression-vm/shell-test 负责私有卷、QMP 身份和退出；原始输入及私有副本均校验完整哈希，QEMU 没有只读锁掩盖后端误写。

普通启动：`test-boot.js <普通构建目录>` 1 项；带 ext2 用 `--ext2 'Source Code/tests/development/ext2/fixtures/ext2-4096.img.gz'`，另 1 项（预览 `--list --ext2`）。两种构建检查实际回调的栈预算及装载上限；追加 selection 4、isolation 4。日常验收 39 项，加独立 UUID 构建启动 1 项；测试强度的 17 次私有变异作为单独开发步骤，不计作业务通过用例。

成功只读本次精确报告：`test-summary.ps1 -ReportFile <JSON>`。10.1 完成时提升稳定入口；B 的 syscall/uaccess 读取验收见下文；C 的故障/终止注入尚未接入。

## 生成和清单

`generate.sh <输出目录>` 在 WSL Debian 以 root 执行。依赖 e2fsprogs、util-linux、coreutils/findutils、Perl、acl、attr；不依赖 Python。实验目录在 `/root`，仅 loop 挂载新建文件，退出清理临时文件和挂载。Windows 仓库输出目录可临时 drvfs 挂载，传入 bash 的脚本须为 LF。已有 `attrs`、`stride512` 两个审核过的样本保持不变。平时测试只读仓库样本，不启动 WSL。

- `generator-versions.txt` 记录版本，`SHA256SUMS` 校验全部压缩镜像和 NUL 清单。
- 每份 `*-tree.nul` 是 `find -printf` 的 12 字段记录：类型、inode、链接数、UID、GID、八进制权限、长度、512 字节块数、mtime、ctime、相对路径、链接目标。字段以 NUL 分隔，根路径为空，保留非 UTF-8 字节。
- `*-hashes.nul` 是 `sha256sum -z` 的输出，路径以 `./` 开头；不包含 `sparse`。`*-super.txt` 提供独立的 UUID/块数/块大小，宿主生成二进制期望值，不能从待测解码器取预期。
- `*-fsck.txt` 是卸载后 `e2fsck -fn` 结果；建树后先 `-fyD` 建索引，再创建删剩 2 项的目录，避免该目录被压实。revision 0 用无特性格式创建后 debugfs 设置修订号，以适配本机 mke2fs。
- 三种主镜像为 33 MiB，含不完整末组、800 项 HTree、255 字节/共同前缀/空格/中文/非 UTF-8 名称、40 层目录、60/900 字节软链接、特殊节点、400000 字节连续文件、`chattr +c` 文件/目录和 2000 项删剩 2 项的目录。
- revision 0 使用同一目录树，去掉大稀疏文件；plain 为 1 KiB/每组 2048 块/128 字节 inode，关闭 sparse_super/filetype/resize_inode/dir_index，验证每组备份。attrs 验证真实共享外部 ACL/xattr，stride512 验证大 inode 步长；真实 ext3/ext4 仅用于拒绝测试。
- `large.segments.gz` 是接近 128 GiB 的真实稀疏卷非零区段包：8 字节 `SINOSEG1`、u64 LE 总长度，之后每条为 u64 LE 偏移、u32 LE 长度、原始数据；区段按位置递增、扇区对齐，未存区段读零。宿主无需分配或展开 128 GiB。`large-tail.txt` 证明文件的数据块位于卷末段。

时间、inode generation、部分 UUID 会随重生成变化，应将镜像、清单和证据一起审核。变异脚本及其私有源码副本放在 Build Output，不入库。

## B 的真实 Ring 3 验收

`node 'Source Code/tests/development/ext2/ring3.js' <ext2-4096/ext2-1024/ext2-2048/rev0> <ShellBridge 构建目录>`；以 `--list` 替换构建目录预览，依次为 8/2/2/1 项。ext2qa.snx 仅打包进 ShellBridge，caps=0，使用正式文件 syscall 和 SDK。常规文件属性/内容与 Debian 清单及 sha256sum 比对；目录用 65536/288 字节缓冲，比较原始名称、类型、inode 的集合摘要；revision 0 必须返回 Unknown。宽偏移覆盖每级间接边界、4 GiB 以及空洞。

4096 组还覆盖 v1/v2 归属拒绝、双向跨归属改名、只读修改拒绝、无 COMMIT/带 COMMIT 两种目录提交（设备命令计数不增加）、真实 ProcessCreate 委派、越界拒绝与同时打开的硬链接身份。每次正常完成都经过现有进程清理；新 HELLO 释放会话根目录后，打开状态、节点、临时缓冲及 inode pin 回到零，挂载引用仍为 2；全局 Object 引用数和活槽数回到启动基线。所有镜像输入与私有副本做完整哈希校验。

SCS2 op8 显式请求根目录权利，并通过现有启动结构单独交付 legacy /boot 的执行/委派目录，以便探针启动受限子进程；普通读取用 READ|LOOKUP|ENUM|DELEGATE，修改/COMMIT 拒绝测试另请求权利。取得根目录由可睡眠内核线程执行，控制包收到 Again 时仅重试尚未启动的请求。主循环不读取 ext2。C 的用户页 OOM、blkdebug 和取消注入不在本组。

B 修正覆盖：4096 组新增 close-flight（读取/目录/深路径轮换 24 轮）和 output-flight（解除映射/改只读交替 16 轮）。每轮准备后给出日志标记，宿主设置现有单次 ATA 延迟，并核对实际进入延迟等待；客户机确认操作未完成时关闭句柄或撤回输出。关闭后立即打开 7 个文件并核对身份。分流用例含跨页路径、200 次失败打开不消耗 cookie；委派含无 DELEGATE 和越权拒绝。continuous 每个 512 字节扇区带递增编号，fsck 证据重生成前清空，脚本固定 LF。
