# Pavonis OS

Pavonis OS（孔雀座）是一个面向 32 位 x86 计算机的操作系统。系统启动后会进入 PavoShell，目前支持 文件管理、编辑文本、运行程序，命令与管道组合。
当前开发版本：0.14.12

项目从 [SkysoftStudio-Felix/SINO-OS](https://github.com/SkysoftStudio-Felix/SINO-OS) 的 `bf0cad1` 版本分支而来。目前独立维护内核和用户态程序，主要开发工作集中在内存管理、进程隔离和命令行环境上。

**在 QEMU 中运行的 PavoShell**

[![QEMU 中的 PavoShell 界面](Documentation/Screenshots/PavoShell.png)](Documentation/Screenshots/PavoShell.png)

**HP Compaq 6730b 真机启动照片**

[![HP Compaq 6730b 真机启动照片](Documentation/Screenshots/real_machine.jpg)](Documentation/Screenshots/real_machine.jpg)

## 内存管理

### 内核如何管理物理内存

启动时，内核会读取 BIOS 提供的 E820 内存地图，确定哪些物理内存可以使用。内核先用一小部分内存建立启动页池，等内核页表准备好后，再将高端内存纳入管理。

内核分别为低端内存和高端内存建立页池，使用伙伴分配器（Buddy）来分配和回收连续的物理页。对于经常创建和释放的小对象，内核还提供了 slab 缓存。其他内核代码可以通过 `kmalloc` 和 `kzalloc` 申请内存，使用完毕后调用 `kfree` 释放。

如果内核需要访问直接映射范围以外的物理页，可以用 `kmap` 建立临时映射，访问结束后再用 `kunmap` 解除映射。用户程序则可以通过进程页表来访问映射到用户空间的高端物理页。

### 用户程序如何使用内存

内核使用 VMA 区间树来管理每个进程的用户地址空间。程序申请匿名内存时，内核先记录这段地址范围，等程序实际访问时再分配物理页。每个进程默认最多可以申请 128 份匿名内存，拆分后最多可以保留 512 个片段。

主线程的栈预留 1 MiB。工作线程默认使用 16 KiB 的栈，程序也可以在 4 KiB 到 1 MiB 之间指定大小。创建线程时，内核只为栈顶分配一页物理内存，其余部分按需分配。每个栈下方都留有 16 KiB 的保护区，用来检测栈越界。

当程序把缓冲区地址传给内核时，内核会先检查整个地址范围和访问权限，再在用户空间与内核之间复制数据。

### 内存不足时会发生什么

内核根据页池中空闲页的比例，将内存状态分为正常（Normal）、偏低（Low）和紧张（Critical）三个等级。它还会分别统计每个进程占用的匿名页、用户栈页和低端物理页，供开发者查看，也供内核做回收决策。

如果一段缓存的内容可以重新生成，程序可以把这段匿名内存标记为可丢弃。内存紧张时，内核可以回收这些页面。必要时，内核也会根据回收优先级选择并终止进程。

具体实现见 [内存管理与用户空间访问](Source%20Code/docs/mm-access.md)。

## 进程与线程

系统为内核进程保留了独立的位置，另外可以容纳 64 个用户进程。全系统最多可以保存 1024 条线程记录，其中每个进程最多占用 64 条。每个进程都有独立的页目录，每个线程都有独立的内核栈，可用空间为 8 KiB。

### 线程调度

调度器把线程分为内核、系统和用户三类，共设六个调度级别。

- **内核线程**占用最高的一级，优先处理内核工作。
- **系统线程**占用一级。由内核启动的控制台宿主 `conhost` 属于这一类。用户自行启动同一个程序时，它仍按普通用户程序调度。
- **用户线程**使用其余四级。调度器根据线程使用 CPU 的情况调整级别，四个级别的执行额度分别为 2、4、8 和 16 个时钟节拍（tick）。

每一级都有两条先进先出（FIFO）队列。一条存放普通就绪线程，另一条存放因设备事件而被唤醒的线程。这样，调度器可以单独安排刚刚等到设备响应的线程。内核执行期间不进行抢占。

进程的回收优先级与 CPU 调度级别相互独立。回收评分的范围是 −1000 到 400，进程在前台和后台之间切换时，评分也会随之调整。

### 等待与唤醒

当线程等待管道数据、终端输入或子进程结束时，内核可以让这个线程休眠。同一进程中的其他就绪线程仍然可以运行。内核会检查等待对象的代数，避免把复用同一编号的新对象误认为原来的对象。

程序可以通过 `join` 等待一个线程结束并取得结果。每个可等待的线程只允许一个调用者领取结果。如果不需要结果，可以用 `detach` 分离线程。程序还可以使用手动复位事件（Event），一次唤醒所有正在等待该事件的线程。

### 权限模型

新程序使用严格策略启动，初始能力集为空（`caps=0`）。内核默认拒绝访问，只允许程序使用白名单中明确开放的操作。对于需要句柄的操作，内核还会检查进程是否持有相应的句柄和权限。

兼容策略保留了旧程序使用的公共读取接口。访问其他受限的兼容接口时，内核会检查程序启动时获得的能力。

更多细节见 [任务子系统](Source%20Code/docs/task-subsystem.md) 和 [编号的分配与复用](Source%20Code/docs/identifier-lifetime.md)。

## 文件系统

Pavonis OS 支持读写标准 ext2 文件系统，也能读写由 Linux 创建的 ext2 镜像，前提是镜像启用的特性都在系统支持范围内。应用程序通过虚拟文件系统（VFS）访问文件，具体的磁盘读写由 ext2 后端负责。

系统卷以只读方式挂载，启动程序存放在 `/boot` 下。可写的数据卷挂载在 `/home`，进入 PavoShell 后，默认工作目录是 `/home/user`。

文件名最长为 255 字节，路径缓冲区为 4096 字节，包含末尾的空字符。文件长度和读写位置都使用 64 位整数表示。ext2 后端负责分配和回收数据块与 inode，并通过多级间接块来寻址大文件。复制大文件时，系统会分批读写，无需把整个文件装入内存。

修改文件的命令会在报告成功前提交文件内容和元数据，并刷新存储设备。如果操作被取消或进程退出，内核会在后台分批释放相关的磁盘资源。

系统会在支持范围内保留 Linux 文件的所有者、权限、扩展属性和访问控制列表（ACL）。Pavonis OS 目前是单用户系统，暂时不依据 Unix 用户身份来判断访问权限。

## Shell 命令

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

## 运行环境与当前限制

目前我们在 QEMU 和 HP Compaq 6730b 笔记本上测试过 Pavonis OS。系统通过 BIOS 从 MBR 磁盘启动，通过 PS/2 键盘接收输入。现在默认优先使用 VBE 1280×800（160 列、50 行），开机加载时按住 Shift 可强制使用 VGA 80×25。新版像素显示已在 QEMU 验证，HP 实机尚待核对。

在 HP 上运行远程开发版时，可以用 USB 转 RS-232（DB9 母头）线连接 Windows 主机和笔记本的串口，然后通过 PowerShell [执行 PavoShell 命令、上传和下载文件](Documentation/Serial-Remote.md)。

QEMU 默认配置为 4 GiB 内存和一个虚拟 CPU。系统面向主频约为 1–2 GHz 的单核 PC。由于内核采用 32 位非 PAE 分页，它只能管理 E820 标记为可用且位于 4 GiB 以下的物理页。因此，即使机器安装了 4 GiB 内存，系统实际可用的内存也可能少于这个数值。

目前系统只使用一个 CPU 核心，尚不支持多处理器并行运行（SMP）、动态链接或 UEFI 启动。当前版本不提供网络协议栈。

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

## 构建与验证

在 Windows 上构建内核需要 Node.js、支持 i386 目标的 G++ 和 GNU Binutils。仓库已经附带 NASM。内核和用户程序使用 freestanding C++17 编写，关闭了异常和 RTTI。用户程序还需要 WSL Debian 中的编译工具，完整的环境要求见 [源码 README](Source%20Code/README.md)。

安装好 QEMU 后，在仓库根目录运行 `启动开发版.cmd`，脚本会重新构建系统并启动虚拟机。如果只想生成镜像，可以在 PowerShell 中运行下面的命令。

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly
```

构建生成的 `PAVONIS.img` 是一个 BIOS/MBR 硬盘镜像。默认情况下，QEMU 从第三个 IDE 位置加载这个镜像。有关系统分区和启动过程的说明，见[引导布局](Source%20Code/docs/boot-image.md)。

**使用 Rufus 的 DD 模式或 `dd` 将镜像写入 U 盘会覆盖整盘数据。** 写入前请核对目标设备，并备份需要保留的文件。

如果要验证代码改动，可以根据[模块选测指南](Source%20Code/tests/TESTING.md)选择对应的测试。

## 许可

项目代码采用 [MIT](LICENSE)，保留上游版权。随源码提供的 NASM 采用 BSD-2-Clause，详见 [Documentation/Licenses](Documentation/Licenses) 和 [Source Code/SOURCES.md](Source%20Code/SOURCES.md)。

