# PAVONIS 系统架构

## 基础决策

使用 BIOS/MBR 引导链、自有内核、VFS 和 VGA 文字控制台。采用原生 ABI，不兼容 Win32/PE。WSL Debian 的 Clang/LLD 直接生成 i386 ELF32 用户程序。

## 硬件与引导

32 位 x86 保护模式，BIOS 引导。BIOS 通过 EDD 读取内核，IDE 唯一匹配时由内核按需读系统卷。其他情况下加载器在直映区高端预载实际 ext2 内容。布局定义在 `src32/boot-layout.h`。E820 分配器管理 4 MiB 起、4 GiB 以下的可用物理页。内核直接映射到 1 GiB，高页通过 `kmap` 临时访问。

系统 ext2 卷只读，数据 ext2 卷挂载到 `/home`；修改命令自动提交工作区。

## 文件系统（vfs/）

`src32/vfs/` 提供节点引用、挂载、路径、目录授权、范围 I/O、发布和回收；`src32/fs/ext2/` 提供标准 ext2 后端。`filesys.cpp/h` 将现有 Object/句柄接到 OpenFile 和 v2 请求执行器。普通 Shell 与测试构建均使用这条路径，旧 RAM 节点树、FAT12 和快照实现已删除。

系统卷作为只读根包含 /boot，数据卷覆盖 /home。系统卷失败停止启动；数据卷失败提供只读工作区并显示原因，不自动格式化未知盘。块设备使用 u64 范围检查、有界 PIO 和 LBA28/48 寻址。跨越 128 GiB 边界需要设备支持 LBA48。卷选择支持裸卷/MBR 主分区、唯一候选或 UUID 策略。详见 [VFS](vfs-core.md)、[启动](ext2-startup.md) 和 [卷选择](volume-selection.md)。

## 内存管理（mm/）

内核内存子系统独立为 `src32/mm/` 模块：

- **物理页分配器**（`page.cpp`、`page_internal.h`）：Buddy 双向链表管理低端和高端两个池的 E820 可用物理页，支持对齐拆分/合并及连续页线性兜底（`kpage_alloc_contiguous`），启动自检覆盖位压缩元数据、zone 隔离与空闲链一致性
- **Slab 缓存**（`slab.cpp`）：8–1024 字节八个 power-of-2 大小类，整页管理，分配位图检测双释放，空页即还 buddy
- **内核通用堆**（`kmalloc.cpp`）：`kmalloc`/`kzalloc`/`kfree`，≤1024 字节走 slab。大请求优先取完整 buddy 块，快路径失败时搜索符合请求页数的连续区间。页归属隔离普通内核页与堆页。
- **分页管理**（`paging.cpp`）：
  - 启动阶段：`paging_bootstrap` 建立初始临时页表，`init_kernel_page_tables` 切换到正式内核页表（两阶段 CR3 不同）
  - 每进程独立页目录，内核恒等映射共享且仅限 Ring 0
  - 用户映像从 `0x40000000` 开始，代码页只读，数据页可写
  - 每条用户栈紧邻下方保留 16 KiB 无映射保护区
  - `paging_user_map` 支持在不同 4 MiB 区间内建立映射，按需创建各自的页表
- **用户缓冲区校验**（`uaccess.cpp`）：所有系统调用的用户指针经过页表权限检查，覆盖跨页、无效尾页和嵌套指针场景
- **用户虚拟区间**（`mm/address_space.cpp`、`mm/vma.cpp`、`mm/range.cpp`）：每进程一份 `AddressSpace`，持有 VMA 树、匿名分配记录、配额和事务门禁。VMA 树登记映像、参数页、线程栈和匿名区。匿名选址（`vma_find_gap`）优先取首选区内最低的可用区间，不足时回退到参数区之前并避开映像。匿名映射按需分配零页。同一分配内的范围改权和部分解除映射由 `mm/range.cpp` 分批准备和提交。预留配额或 VMA 元数据耗尽时返回 `S_LIMIT`。物理页不足时走缺页重试或系统调用的 `S_NOMEM` 路径。
- **XQTB 格式**：加载器接受 Pavonis ABI 1，映像地址须低于参数页，链接基址为 `0x40000000`

## 进程与线程

64 个用户进程槽，另有独立内核进程槽；全局 1024 个线程槽，每进程最多 64 条线程记录和 255 个句柄。每进程有独立页目录，每线程有 8 KiB 可用内核栈和 4 KiB 无映射保护页。用户选择子 1B/23，IOPL=0，无 I/O 位图。调度采用三类六级队列，用户反馈级别的执行额度为 2/4/8/16 tick；内核和系统调用有意不可抢占。用户线程支持 x87 浮点上下文，不支持 SIMD。

INT 0x80 提供有界的文件、进程、线程、同步事件、句柄和文本会话原语。CPL3 故障终止该进程，CPL0 故障仍然 panic。代际标记句柄检查对象类型和访问权限，进程退出时回收对象和地址空间。

## 权限策略

权限模型分两层：

- **兼容策略**：按启动时授予的能力访问旧式全局接口，供兼容程序和探针使用
- **严格策略**（`caps=0`）：默认拒绝一切，仅允许白名单中的系统调用。Shell、文件工具和新用户程序均运行在此策略下

严格进程的标准流和文件权限通过显式句柄授予。ShellBridge 中的 `run -s` 选择严格策略。

## 系统调用接口

功能掩码由 src32/api.h 中的 SYSTEM_FEATURES 定义。

| Feature 位 | 值 | 说明 |
| --- | --- | --- |
| SYSTEM_INFO | 1 | 只读系统查询 |
| STRICT_POLICY | 2 | 严格进程策略 |
| START_INFO | 4 | 启动信息查询 |
| COMPLETION | 8 | 进程完成记录 |
| BOUNDED_RUN（退役） | 16 | 不再发布此 feature，旧编号拒绝 |
| FILE_OBJECTS | 32 | 目录授权、文件对象、区间 I/O |
| PIPES | 64 | 管道（全局 64 个） |
| TERMINALS | 128 | 文本会话后端 |
| CALENDAR | 256 | 日历查询 |
| WORKSPACE | 512 | 写工作区与目录提交 |
| LINE_EDIT | 1024 | 行编辑接口 |
| ANON_MEMORY | 2048 | 匿名内存映射 |
| ANON_LAZY | 4096 | 按需分配 |
| THREAD_WAIT | 16384 | 管道、完成记录、终端字节和交互结果的线程级阻塞等待 |
| EVENT_WAIT | 32768 | Event 阻塞等待 |
| THREAD_JOIN | 65536 | 线程创建、join 和 detach |
| RECLAIM | 131072 | 进程回收优先级 |
| PROCESS_GROUP | 262144 | 进程组 |
| PURGEABLE | 524288 | 可丢弃匿名内存 |
| MPROTECT | 1048576 | 匿名映射读写保护 |
| MPROTECT_RANGE | 2097152 | 匿名分配内的范围改权 |
| ANON_UNMAP_RANGE | 4194304 | 匿名分配内的部分解除映射 |
| PROCESS_CREATE | 8388608 | 显式映像来源、目录授权和标准流的进程创建 |
| FOREGROUND_JOB | 16777216 | 前台作业控制 |
| PROCESS_FS | 33554432 | 进程根与工作目录 |
| STARTUP_VECTOR | 67108864 | 参数与环境向量 |

详细契约见 [os-interface.md](os-interface.md)。

## 文字控制台与用户程序

普通镜像由内核启动唯一受信任的 `conhost.xqtb`，再启动严格 Ring 3 的 `pvsh.xqtb`。
conhost 管理 128 行历史、键盘滚屏和输入行显示；内核将逻辑区域提交到 VBE 像素或 VGA 文字后端，前景与背景各 16 色。见[显示交接与映射](framebuffer.md)。
Shift+PageUp/PageDown 浏览历史时保持视口，并将当前输入光标所在行固定在底部。
ShellBridge 镜像保持独立无窗口测试通道。

正式产品包含 conhost、pvsh、gcmd 和独立编辑器 edit，均为 Ring 3 程序，conhost 启动并监督 pvsh，pvsh 直接创建命令进程。

## RTC 与时间

`rtc.cpp` 为时间系统调用及 ext2 时间字段提供 RTC 日历来源。采样或解码失败时保留上次样本，样本超过 200 tick 时返回 `S_AGAIN`。SYS_TIME 校验输出缓冲区后复制缓存值。

## 当前限制

- 无 SMP、阻塞式内核续体、动态链接器、用户账户或加固安全边界
- 文件权限仅区分可写用户 home 和受保护系统路径
- 不是生产安全系统

## 参考

- [Intel SDM](https://www.intel.com/content/www/us/en/developer/articles/technical/intel-sdm.html) Volume 3：保护模式、分页和 TSS
- 原创项目代码，未导入 Windows/FreeDOS/Linux 内核实现
