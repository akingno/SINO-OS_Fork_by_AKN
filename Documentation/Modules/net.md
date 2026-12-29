# 网络

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

由 net_poll 和对应用户态请求定位。回环测试无法证明实体网卡工作。

## 阅读入口

相关文档按需查阅。[network](../../Source%20Code/docs/network.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/net.h`](../../Source%20Code/src32/net.h)
- [`src32/net.cpp`](../../Source%20Code/src32/net.cpp)
- [`user/netlib.cpp`](../../Source%20Code/user/netlib.cpp)
- [`tests/guest/nettest.cpp`](../../Source%20Code/tests/guest/nettest.cpp)

## 何时查看其他模块

改变空闲唤醒转 [进程、线程与调度](task.md)。系统调用变化转 [系统调用与权限](abi.md)。

## 开发约束与补充说明

- 网络使用回环接口

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 网络 | src32/net.h、src32/net.cpp:net_poll、user/netlib.cpp | `regression.ps1 -Suite network`（仅回环） |
