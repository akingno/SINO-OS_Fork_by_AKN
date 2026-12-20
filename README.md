# SINO OS Fork by Akingno

SINO 是一个 32 位 x86 操作系统，专注内核、内存管理和用户态 CLI，启动后直接进入单色文字 Shell。

> Fork 于 [SkysoftStudio-Felix/SINO-OS](https://github.com/SkysoftStudio-Felix/SINO-OS) (`bf0cad1`) 的独立衍生版本。本 fork 独立维护内核与用户态 CLI。

## 内存管理

内核的内存子系统在 `mm/` 和 `task/` 模块，已实现：

- E820 物理页管理、分阶段初始化（启动池 → 内核页表 → 高内存扩展）
- 低端和高端 buddy 页池、slab 缓存以及内核通用堆 `kmalloc` / `kzalloc` / `kfree`
- 每进程独立页目录，用户映像从 `0x40000000` 起，代码只读、栈有守护页
- 用户地址校验与安全复制（`uaccess`）
- VMA 区间树管理用户映射。匿名内存按需分配，每进程默认最多 128 份分配和 512 个片段，预留与驻留上限默认取布局允许的匿名页容量（首选区约 2040 MiB），支持范围改权与部分解除映射
- 内核用 `kmap` 临时映射直接映射范围之外的物理页，再用 `kunmap` 解除临时映射。用户程序通过进程页表访问映射到用户空间的高端物理页。
- 逐进程物理页计量（`pages_used`），用于回收决策
- 分级水位线（Normal / Low / Critical），按空闲页占已发布页池的比例划分
- 内存压力时按回收优先级自动终止进程，每轮最多一个受害者，负分进程受保护
- 可丢弃匿名内存（purgeable），用户程序可标记缓存区为可回收；内存压力时内核优先丢弃未锁定的缓存页，避免终止进程

详见 [内存访问契约](<Source Code/docs/mm-access.md>)。

## 进程与线程

任务子系统在 `task/` 模块，已实现：

- 64 进程 × 4 线程（slot 0 主线程，1-3 worker），每进程独立页目录与 32 KiB 内核栈 + 4 KiB 保护页
- 对象每槽独立 32 位 generation，句柄 cookie 跨所有进程均衡分配
- joinable 线程支持单消费者阻塞 join（带超时）与 detach；退出先释放栈，记录在消费后回收
- 侵入式 FIFO 就绪队列，用户态每 2 tick 抢占，内核不可抢占；空闲时 `sti; hlt` 休眠
- 管道读写、终端读取、进程完成、Event 和 join 均支持带超时的线程级阻塞，等待按对象代数校验
- 手动复位 Event 支持显式阻塞与广播唤醒
- 回收优先级评分（−1000 ~ 400），按前后台状态动态调整；进程组共享回收命运

权限模型：严格策略（`caps=0`）默认拒绝，仅白名单授权——新程序均在此策略下运行；兼容策略按启动时授予的能力访问兼容接口。

详见 [任务子系统契约](<Source Code/docs/task-subsystem.md>) 与 [编号生命周期](<Source Code/docs/identifier-lifetime.md>)。

## SI-SHELL

可用命令包括 `cd`、`pwd`、`ls`、`stat`、`tree`、`find`、`cat`、`view`、`head`、`tail`、`wc`、`grep`、`hexdump`、`touch`、`mkdir`、`rm`、`rmdir`、`write`、`append`、`cp`、`mv`、`sync`、`date`、`time`、`uptime`、`uname`、`ver`、`whoami`、`hostname`、`env`、`about`、`credits`、`run`、`kill`、`sleep`、`echo`、`history`、`help`、`which`、`clear`、`status`、`exit`。

## 当前限制

- 32 位 x86 BIOS/MBR，仅在 QEMU 上验证（标准 VGA + PS/2）
- 文字控制台使用 ASCII 显示与 US 键盘输入
- VFS 全局最多 128 个节点，单文件上限 64 KiB；`/boot` 为只读 FAT12 启动卷
- 无 SMP、无动态链接、无用户账户、无 UEFI
- 网络仅回环验证

## 仓库结构

```
Source Code/          唯一的开发源码目录
  src32/              内核（C++17 + x86 汇编）
    mm/               内存管理子系统
    task/             进程、线程与调度
    sync/             单核同步基础
  user/               Ring 3 用户态程序
  tools/              构建、发布与共享开发工具
  tests/              宿主测试、客户机探针与测试辅助代码
  docs/               技术契约文档
Documentation/        项目文档与许可
```

默认运行配置为 **4 GiB RAM、单核**，目标为约 1–2 GHz 的单核 PC。32 位非 PAE 根据 E820 管理 4 GiB 以下的可用页，不保证全部安装内存可用。

## 构建与验证

Windows 下运行 `启动开发版.cmd`，重新构建并启动 QEMU；仅构建使用：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly
```

源码使用 freestanding C++17，关闭异常和 RTTI。构建需要 Node.js、Python、支持 i386 目标的 G++ / GNU Binutils 和仓库内的 NASM，运行需要 QEMU。环境与目录说明见 [源码 README](<Source Code/README.md>)；验证按 [模块选测指南](<Source Code/tests/TESTING.md>) 选择相关专项。

## 许可

项目代码采用 [MIT](LICENSE)，保留上游版权。随源码提供的 NASM 采用 BSD-2-Clause，详见 [Documentation/Licenses](Documentation/Licenses) 和 [Source Code/SOURCES.md](<Source Code/SOURCES.md>)。
