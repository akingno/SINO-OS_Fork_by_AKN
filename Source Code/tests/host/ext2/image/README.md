# ext2 镜像生成与内存设备

B0 稳定独立专项，命令 `node 'Source Code/tests/host/test-ext2.js' image '<本轮构建目录>'`，先加 `--list`，共 8 项。需先构建普通镜像；显式读取本轮构建目录的 build.json、boot-manifest.json、ISO、system.ext2 和 empty-data.ext2；先核对当前源码、ISO 及镜像大小/哈希，旧构建或损坏副产物拒绝。LLVM-MinGW 与 WSL Debian/e2fsprogs 必需；生成工具自身只依赖 Node。

覆盖实际系统文件逐字节读取、空工作区、跨块组/二级间接块、只读内存设备边界、确定性、容量失败、非法输入与 Linux fsck。仅在 Build Output/dev/runs 私有目录生成镜像及证据，不修改用户盘；报告使用精确路径交给 test-summary.ps1。新增单元另构建普通及 ShellBridge 镜像；B0 不切换启动调用者。

已在 B0 验收后提升，不加入默认回归；无需临时活动登记。

现有 8 项内合并备份超级块/GDT、权限、UUID golden、CLI/source、失败临时文件清理、地址回绕/可写设备拒绝及旧构建/损坏镜像拒绝。large 镜像扩展到 300 MiB，Linux clean 检查同时拒绝非零退出码和输出中的 ? no，并用故意错误总计数验证拒绝。128 GiB 仅参数上界，未实测。
