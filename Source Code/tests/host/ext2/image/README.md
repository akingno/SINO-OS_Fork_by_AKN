# ext2 镜像生成与内存设备

B0 稳定独立专项，命令 `node 'Source Code/tests/host/test-ext2.js' image`，先加 `--list`，共 8 项。需先构建普通镜像；读取 build32 的本次 manifest、系统/数据 ext2 副产物和 sino.img。GCC 与 WSL Debian/e2fsprogs 必需；生成工具自身只依赖 Node。

覆盖实际系统文件逐字节读取、空工作区、跨块组/二级间接块、只读内存设备边界、确定性、容量失败、非法输入与 Linux fsck。仅在 Build Output/dev/runs 私有目录生成镜像及证据，不修改用户盘；报告使用精确路径交给 test-summary.ps1。新增单元另构建普通及 ShellBridge 镜像；B0 不切换启动调用者。

已在 B0 验收后提升，不加入默认回归；无需临时活动登记。
