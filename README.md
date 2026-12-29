# Pavonis OS

PAVONIS 是一个 32 位 x86 操作系统，专注内核、内存管理和用户态 CLI，启动后直接进入支持 16 色的 PavoShell（`/boot/pvsh.xqtb`）。

> Fork 于 [SkysoftStudio-Felix/SINO-OS](https://github.com/SkysoftStudio-Felix/SINO-OS) (`bf0cad1`) 的独立衍生版本。本 fork 独立维护内核与用户态 CLI。

## 内存管理

内核的内存子系统在 `mm/` 和 `task/` 模块，已实现：

- E820 物理页管理、分阶段初始化（启动池 → 内核页表 → 高内存扩展）
- 低端和高端 buddy 页池、slab 缓存以及内核通用堆 `kmalloc` / `kzalloc` / `kfree`
- 用户主栈预留 1 MiB，工作线程栈默认 16 KiB、可选 4 KiB–1 MiB。两类栈各有 16 KiB 无映射保护区，创建时只分配栈顶一页。程序的整页 BSS 首次访问时分配零页
- 用户地址校验与安全复制（`uaccess`）
- VMA 区间树管理用户映射。匿名内存按需分配，每进程默认最多 128 份分配和 512 个片段，预留与驻留上限默认取布局允许的匿名页容量，支持范围改权与部分解除映射
- 内核用 `kmap` 临时映射直接映射范围之外的物理页，再用 `kunmap` 解除临时映射
- 用户程序通过进程页表访问映射到用户空间的高端物理页
- 分别统计每进程的匿名页、用户栈页和低端物理页占用，用于内存观察与回收决策
- 分级水位线（Normal / Low / Critical），按空闲页占已发布页池的比例划分
- 内存压力时按回收优先级自动终止进程，每轮最多一个受害者，负分进程受保护
- 可丢弃匿名内存（purgeable），用户程序可标记缓存区为可回收；内存压力时内核优先丢弃未锁定的缓存页，避免终止进程

详见 [内存访问契约](Source Code/docs/mm-access.md)。

## 进程与线程

任务子系统在 `task/` 模块，已实现：

- 64 个用户进程槽，另有独立内核进程槽；全局 1024 个线程槽，每进程最多 64 条线程记录
- 每进程独立页目录；每线程独立 8 KiB 可用内核栈，下方有 4 KiB 无映射保护页
- 对象每槽独立 32 位 generation，句柄 cookie 跨所有进程均衡分配
- joinable 线程支持单消费者阻塞 join（带超时）与 detach；退出先释放栈，记录在消费后回收
- 三类六级调度，各级使用普通与设备唤醒 FIFO 队列；用户线程按反馈级别取得 2/4/8/16 tick 的执行额度，内核不可抢占；空闲时 `sti; hlt` 休眠
- 管道读写、终端读取、进程完成、Event 和 join 均支持带超时的线程级阻塞，等待按对象代数校验
- 手动复位 Event 支持显式阻塞与广播唤醒
- 回收优先级评分（−1000 ~ 400），按前后台状态动态调整

权限模型：严格策略（`caps=0`）默认拒绝，仅白名单授权——新程序均在此策略下运行；兼容策略按启动时授予的能力访问兼容接口。

详见 [任务子系统契约](Source Code/docs/task-subsystem.md) 与 [编号生命周期](Source Code/docs/identifier-lifetime.md)。

## 文件系统

文件系统由 `vfs/` 通用接口和 `fs/ext2/` 后端组成，已实现：

- 标准 ext2 读写，与 Linux 创建的文件系统镜像互操作
- 系统卷只读，包含 `/boot` 程序；数据卷在 `/home`，工作区在 `/home/user`
- 支持最长 255 字节名称、4096 字节路径缓冲，以及 64 位文件长度和偏移
- 块与 inode 分配回收、多级间接块、大文件流式复制
- 修改命令成功前会自动提交数据、元数据并刷新设备
- 退出和取消会通过有界后台回收释放磁盘资源
- 保留支持范围内的 Linux 所有者、权限、扩展属性和 ACL 元数据；因为本系统无其他用户，所以并不使用 Unix 的身份判权

## Shell 快速上手

输入 `help` 按类别列出命令，用 `help 命令名` 查看参数和选项，例如 `help grep`、`help edit` 或 `help colors`。别名也可查询，例如 `help dir`。

| 用途 | 命令 |
| --- | --- |
| Shell 与环境 | `help`、`pwd`、`cd`、`history`、`clear`、`colors`、`env`、`export`、`unset`、`status`、`exit` |
| 文件与目录 | `ls`、`stat`、`touch`、`mkdir`、`rm`、`rmdir`、`cp`、`mv`、`edit` |
| 文本与管道 | `echo`、`cat`、`head`、`tail`、`grep`、`sort`、`uniq`、`tee`、`wc` |
| 系统与计算 | `date`、`uptime`、`free`、`ps`、`dmesg`、`calc` |
| 作业控制 | `jobs`、`fg`、`bg`、`kill` |

用 `|` 连接最多 8 级命令，例如 `cat log | grep -in "warn" >hits`。行尾加 `&` 可让外部命令在后台运行。详见[命令参考](Source%20Code/docs/shell-tools.md)。

- 用 `edit notes.txt` 打开或新建文件。Ctrl+S 保存，Ctrl+X 退出，Ctrl+G 查看[编辑器快捷键](Source%20Code/docs/editor.md)。
- 首次设置配色先执行 `colors init`，再用 `edit ~/config/colors.conf` 修改原有的 `prompt=lightgreen` 为 `prompt=yellow`。保存退出后执行 `colors reload`。详见[配色与 .conf 约定](Source%20Code/docs/config-files.md)。

## 当前限制

- 32 位 x86 BIOS/MBR，仅在 QEMU 上验证（标准 VGA + PS/2）
- 文字控制台使用 ASCII 显示与 US 键盘输入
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

启动文件为 BIOS/MBR 硬盘镜像 `PAVONIS.img`。QEMU 从第三个 IDE 位置启动，系统分区只读。若用 Rufus 的 DD 模式或 `dd` 写入 U 盘，会覆盖整盘并丢失原有数据。详见 [引导布局](Source%20Code/docs/boot-image.md)。

Windows 下运行 `启动开发版.cmd`，重新构建并启动 QEMU；仅构建使用：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly
```

源码使用 freestanding C++17，关闭异常和 RTTI。构建需要 Node.js、支持 i386 目标的 G++ / GNU Binutils 和仓库内的 NASM，运行需要 QEMU。环境与目录说明见 [源码 README](Source Code/README.md)；验证按 [模块选测指南](Source Code/tests/TESTING.md) 选择相关专项。

## 许可

项目代码采用 [MIT](LICENSE)，保留上游版权。随源码提供的 NASM 采用 BSD-2-Clause，详见 [Documentation/Licenses](Documentation/Licenses) 和 [Source Code/SOURCES.md](Source Code/SOURCES.md)。
