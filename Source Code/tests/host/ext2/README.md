# 稳定 ext2 后端专项

生成工具与内存设备：`test-ext2.js image <本轮构建目录>` 8 项（先 --list），先 BuildOnly；生成器本身不依赖 WSL，独立 Linux 验收依赖 Debian/e2fsprogs。细节见 [image/README.md](image/README.md)。

仓库根目录执行 `node 'Source Code/tests/host/test-ext2.js' read`（16 项）或 `reject`（9 项），每次先对相同分组加 `--list`。成功仅看本次精确 JSON 的 test-summary 摘要。该专项直接编译生产后端，不替代真实 syscall/QEMU 验收；Linux 样本说明见 [长期样本](../../fixtures/ext2/README.md)。不加入统一默认回归。

宿主分为读取 16 项、拒绝与回滚 9 项。直接编译生产 ext2/VFS/块设备/选卷代码，只替换分配器和磁盘传输。每个目录用 64 KiB 与 288 字节缓冲枚举，与 Linux 清单逐项核对名称原始字节、类型、inode；再核对整棵树的属性和常规文件 SHA256。5 GiB 稀疏文件单独验证映射边界，不遍历全部空洞。

拒绝组逐位验证三个特性字，覆盖 inode 状态、所有元数据区域的非法指针、目录错误前缀和 UUID 跳过诊断。挂载的分配及读盘逐次失败后，必须能重新取得整卷可写 claim；同用途只读挂载重试不作为释放证明。读取组还检查间接块读取次数、目录扫描预算、近 128 GiB 卷末尾数据以及子目录挂载/父路径/逆序卸载。


## 可写后端

`test-ext2.js write` 19 项（含原状态基础 5 项），`write-faults` 8 项、`write-order` 14 项；均先 `--list`，每组独立运行。实现位于 write/，不依赖 development/，不增加统一注册表的用例数。

生产后端通过正式 mount/选卷/claim 接到 VFS；覆盖 1/2/4 KiB、revision 0、无 sparse_super 的卷、512 字节 inode、三重间接/4 GiB 稀疏偏移、截断再扩展、硬链接替换/旧句柄、删除后写入和有预算回收。外部 ACL/xattr 复制/共享释放、真实默认 ACL 的新建拒绝与改名/替换放行、真实 inode 内属性保留/替换拒绝均有断言。

这些写专项需要本机 WSL Debian root 和 e2fsprogs/acl/attr。linux.js 只临时挂载本轮输出目录；Linux loop 仅使用脚本新建的私有副本，不改仓库原样本或用户磁盘。正常 PAVONIS 输出逐个 e2fsck -fn；另外 Linux 挂载读取并回写，卸载后由生产后端读回。两种中断场景保存修复前、-p 退出码、修复后报告，核对无关已提交文件。faults 逐个故障点断言 Faulted、无后续设备访问及 fence 归还，正常基线也交 Linux 检查；不把所有错误镜像声称为已由 fsck 修复。

报告记录当前源码身份；输入镜像校验 SHA256，生成样本保留 ACL/attr 和 fsck 证据。成功仅使用本轮精确报告摘要，失败查对应 failure.log 或具体镜像的 fsck 报告。本专项不运行 QEMU，不代替 B/C 的正式调用者、设备时序和大文件 cp 性能验收。

write-order 的 14 项为 append/grow/create/mkdir/mkdir-expand/publish-absent/replace/replace-attributes/remove/hardlink-remove/rmdir/rename/rename-sector/rename-directory。每个唯一磁盘状态保留 SHA256、-fn/-p/人工修复及最终 -fn 退出码，实际 ext2 只读挂载核对完整旧/新内容及无关文件。只允许共同契约规定的三类人工状态；跨扇区目录项使用逐扇区刷新，不能靠发出 WRITE 的顺序假定缓存落盘顺序。每窗口最多 16 条有效写，超过即失败；无效写消除和精确扇区去重不减少不同状态，不随机采样。

reclaim-failure 的独立用例已移除；write-faults/reclaim-boundaries 保留初始 pending==1、失败后 fence 完成、I/O错误及 repair_records 保留断言，并对逐读/写/flush故障执行。
