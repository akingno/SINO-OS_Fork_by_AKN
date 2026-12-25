# Linux ext2 长期样本

这里持有 WSL Debian 生成的真实文件系统镜像、NUL 清单、SHA256、fsck/super/debugfs 证据及 LF 生成脚本。日常测试无需 WSL。生成条件、格式和范围见下文。`generate.sh <输出目录>` 需 Debian root；仅挂载脚本新建的临时文件，不操作宿主磁盘。

稳定消费者：`tests/host/test-ext2.js`；临时 Ring 3/故障消费者在 10.2 C 收尾，样本继续保留。修改镜像时同步重新生成清单、块位置和 SHA256SUMS，不能只修改预期数据。

## 生成和清单

`tests/fixtures/ext2/generate.sh <输出目录>` 在 WSL Debian 以 root 执行。依赖 e2fsprogs、util-linux、coreutils/findutils、Perl、acl、attr；不依赖 Python。实验目录在 `/root`，仅 loop 挂载新建文件，退出清理临时文件和挂载。Windows 仓库输出目录可临时 drvfs 挂载，传入 bash 的脚本须为 LF。已有 `attrs`、`stride512` 两个审核过的样本保持不变。平时测试只读仓库样本，不启动 WSL。

- `generator-versions.txt` 记录版本，`SHA256SUMS` 校验全部压缩镜像、NUL 清单和块位置证据。
- 每份 `*-tree.nul` 是 `find -printf` 的 12 字段记录：类型、inode、链接数、UID、GID、八进制权限、长度、512 字节块数、mtime、ctime、相对路径、链接目标。字段以 NUL 分隔，根路径为空，保留非 UTF-8 字节。
- `*-hashes.nul` 是 `sha256sum -z` 的输出，路径以 `./` 开头；不包含 `sparse`。`*-super.txt` 提供独立的 UUID/块数/块大小，宿主生成二进制期望值，不能从待测解码器取预期。
- `*-fsck.txt` 是卸载后 `e2fsck -fn` 结果；建树后先 `-fyD` 建索引，再创建删剩 2 项的目录，避免该目录被压实。revision 0 用无特性格式创建后 debugfs 设置修订号，以适配本机 mke2fs。
- 三种主镜像为 33 MiB，含不完整末组、800 项 HTree、255 字节/共同前缀/空格/中文/非 UTF-8 名称、40 层目录、60/900 字节软链接、特殊节点、400000 字节连续文件、`chattr +c` 文件/目录和 2000 项删剩 2 项的目录。
- revision 0 使用同一目录树，去掉大稀疏文件；plain 为 1 KiB/每组 2048 块/128 字节 inode，关闭 sparse_super/filetype/resize_inode/dir_index，验证每组备份。attrs 验证真实共享外部 ACL/xattr，stride512 验证大 inode 步长；真实 ext3/ext4 仅用于拒绝测试。
- `large.segments.gz` 是接近 128 GiB 的真实稀疏卷非零区段包：8 字节 `SINOSEG1`、u64 LE 总长度，之后每条为 u64 LE 偏移、u32 LE 长度、原始数据；区段按位置递增、扇区对齐，未存区段读零。宿主无需分配或展开 128 GiB。`large-tail.txt` 证明文件的数据块位于卷末段。

时间、inode generation、部分 UUID 会随重生成变化，应将镜像、清单和证据一起审核。变异脚本及其私有源码副本放在 Build Output，不入库。

`*-blocks.txt` 是 Linux debugfs 的数据块位置证据，列入 SHA256SUMS；根目录 .gitattributes 强制 LF，避免 core.autocrlf 改写检出字节。
