# ext2 系统盘生成与只读内存设备（10.2 B0）

`tools/ext2-image.js` 在 Windows/Node 上直接生成标准 ext2，不调用 WSL。CLI：`node tools/ext2-image.js manifest.json output.img`；清单包含 `capacityBytes`、`entries`，每项为绝对镜像路径 `path` 和 `source`（相对清单目录）或 `directory: true`，可选 `mode`（整数，默认文件 0644、目录 0755）。JS 接口还接受 Buffer `data`。缺失祖先自动建立；不接受符号链接、特殊文件、重复路径、点路径、非法 UTF-8 或超过 255 字节的名称。空输出路径必须不存在，不覆盖现有盘。

目录可指定 `reserveBytes`，必须为非负的 1 KiB 整数倍且不超过卷容量；生成器将目录扩到至少此大小，多余块写有效的空目录记录，并计入大小、i_blocks 和空间位图。空数据模板用它为 lost+found 预留 12288 字节，普通文件不接受此选项。

生成格式为 Linux/revision 1、1 KiB 块、128 字节 inode、filetype；无日志、HTree、扩展属性、resize_inode 或 sparse_super。每组都有超级块和 GDT 备份。生成器提供的格式子集不限制后端读取 Linux ext2 的兼容范围。支持多个块组、直接及三级间接映射，维护块/inode 位图、引用数和空闲计数。固定零时间、按 UTF-8 字节序排序、内容导出 UUID；同容量/路径/权限/内容输入得到相同字节，不受源路径、枚举顺序或 mtime 影响。

容量须为 1 KiB 的整数倍，64 KiB 至参数校验上界 128 GiB，仍必须容纳全部组元数据和文件。工具用于构建系统程序与空数据盘，当前逐文件在宿主内存中准备内容，单文件显式上限为 2 GiB−1；不是制作大型用户盘备份的流式工具，不改变 ext2 后端的大文件能力。128 GiB 未实际生成或验收；按现有全组备份布局需写约 10 GiB 元数据，不能把参数上界当成实测能力。稳定专项覆盖系统区、16 MiB 数据盘及 300 MiB 多组镜像。容量/输入失败不发布输出，临时文件清理；成功 fsync 后通过同目录硬链接原子地创建目标，拒绝覆盖竞争。目标目录所在宿主文件系统须支持硬链接。

每次 `build-image32.js` 构建额外生成 `build32/system-<variant>.ext2` 和 `build32/empty-data.ext2`。系统盘使用与现有启动文件清单相同的字节（TXT 沿用 CRLF 规范化），放在小写 `/boot` 路径，并有空 `/home/user`；空数据盘为 16 MiB 的模板，含 `/user` 和 mode 0700 的 `/lost+found`，后者预分配 12 KiB（有效空目录记录），为满盘后的人工找回留空间。16 MiB 是模板选择，不是挂载容量限制。构建副产物可原子替换，仅明确的 build32 目标会被替换，不访问已有个人数据盘。

`boot-layout.h` 共享系统区：起始扇区 770、4990 个扇区（2,554,880 字节），在 769 个保留扇区之后留一个对齐扇区，止于 5760 扇区边界。1 KiB 对齐。10.2 C 已将该区直接写入生成的系统 ext2，删除 FAT 表和目录；只读内存设备将它挂为系统根。空数据模板作为独立发行文件，首次启动复制到 data-ext2.img。

`fs::block::MemoryDevice` 借用不可变内存，初始化一次，不分配内存；对象与背后存储必须长于所有 Device/Volume/文件系统引用。拒绝空指针、空容量、非扇区整数容量、零身份及地址回绕。设备只读且没有写/flush 回调，Volume 统一拒绝写入和 flush；扇区回调独立检查边界。`boot_system_volume` 从完整 2.88 MB 只读设备建立共享系统区视图，不注册 ATA inventory、不参与磁盘自动选卷、不执行挂载。调用者负责选择唯一非零设备身份。

验收以生成系统盘、空数据盘和跨块组大文件镜像为对象：正式 readonly BackendOps + 新内存设备枚举全部目录、逐字节读取所有文件并核对源；Debian `e2fsck -fn` 必须返回 0，不允许修复。报告及私有镜像位于本轮 Build Output/dev/runs，WSL 只负责独立验收。

稳定入口 `node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'`，8 项，先加 `--list`；修改构建脚本另加普通 boot 1。两种构建审计新内存设备读回调的实际栈深度。首次开发验收报告 `ext2-image-VSzDH4/report.json` 为 8/8，通过后迁入 host/ext2/image，活动临时登记已清除。

2026-12-25 最终实施证据（相对 Build Output/dev/runs）：稳定 `ext2-image-cRDmEz/report.json` 8/8，使用 ShellBridge 完整文件清单；普通 `dev-20261225-055351-9112389c/boot-36sGza/boot-report.json` 1/1。同源构建 `regression-20261225-055224-7de9b5f9` 和上述普通构建，源身份 `da56b7ff68ca7d7ff5e6f07d3406ef5ef7f110d3a7715074c3ddb6cc1c68dede`，最大栈 5772/5548 字节，小于 6144；内核 254592/219456 字节。B0 完成，B/C 调用者切换尚未实施。

本轮构建通过 dev-run.record 将 system.ext2、empty-data.ext2 与各自大小/SHA256 一起固化到指定构建目录；image 专项显式接收该目录，拒绝源码身份不匹配、缺失或哈希错误的镜像，不回退 build32。Linux 正常检查同时要求退出码为 0 且输出无 `? no`；故意错误总计数镜像验证此门禁。
