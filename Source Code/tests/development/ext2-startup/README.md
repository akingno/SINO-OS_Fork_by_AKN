# ext2 启动命名空间准备

10.2 B 第一步的临时宿主专项，测试生产 prepare_startup/release_startup，尚不替代内核 init、加载器和 Shell 的候选 VM 验收。

预览：`node 'Source Code/tests/development/ext2-startup/test.js' --list`。执行：同一命令将 --list 替换为本轮 BuildOnly 构建目录，4 项。需 GCC、WSL Debian/e2fsprogs；两种内核编译包含 startup.cpp。使用固化的系统/数据镜像并核对源码身份和哈希；所有输出保留在本轮 Build Output/dev/runs/ext2-startup-*。

覆盖可写数据卷自动创建 user 并提交（Linux -fn/无 ? no），缺失/损坏/歧义/只读缺 user 的回退，已有 user 的只读卷，以及系统程序缺失/根已占用的逆序回滚和引用/claim 基线。B 接入真实启动后将这些行为迁入 VM 专项，删除临时宿主组合入口或合并稳定 mount 覆盖；不默认加入回归。

候选 VM：`node "Source Code/tests/development/ext2-startup/vm.js" --list` 预览 2 项，然后传同次 `SINO_EXT2_CANDIDATE=1` ShellBridge BuildOnly 目录。验证内存系统根、私有数据盘和实际 gsh/gcmd 流式文件命令；不是 C 默认切换验收。
