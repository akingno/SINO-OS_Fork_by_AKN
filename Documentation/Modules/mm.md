# 内存管理

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

改 Buddy 从 page.cpp 和 page_internal.h 开始，核对分配、归还、分区和水位。只改分配器内部，无需读取文件系统。

15.7 将 0x1f0000 保留为 PDE 1023 的显存页表，避开 KMAP 和用户空间。paging.cpp 的 mapVideo 在启动分页前验证并建立，正式目录冻结前继承。变动时查 src32/framebuffer.h、boot-layout.h 和 loader.asm，选 infrastructure 的 model.terminal 边界及普通 test-boot.js。详见[显示交接](../../Source%20Code/docs/framebuffer.md)。

## 阅读入口

相关文档按需查阅。[mm-access](../../Source%20Code/docs/mm-access.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`src32/mm/page.cpp`](../../Source%20Code/src32/mm/page.cpp)
- [`src32/mm/slab.cpp`](../../Source%20Code/src32/mm/slab.cpp)
- [`src32/mm/kmalloc.cpp`](../../Source%20Code/src32/mm/kmalloc.cpp)
- [`src32/mm/paging.cpp`](../../Source%20Code/src32/mm/paging.cpp)
- [`src32/mm/vma.cpp`](../../Source%20Code/src32/mm/vma.cpp)
- [`src32/mm/address_space.cpp`](../../Source%20Code/src32/mm/address_space.cpp)
- [`src32/mm/uaccess.cpp`](../../Source%20Code/src32/mm/uaccess.cpp)

## 何时查看其他模块

涉及文件页所有权或淘汰时转 [文件页缓存](cache.md)。改缺页、回收候选或进程销毁时转 [进程、线程与调度](task.md)。用户地址或调用约定变化再看 [系统调用与权限](abi.md)。

## 开发约束与补充说明

- AddressPolicy 默认 128 份匿名分配、512 个片段，显式记录使用非回绕 64 位身份；预留/匿名驻留各有独立策略与计数。匿名选址优先 `[0x80105000, 0xFF800000)`，不足时回退到参数区之前并避开实际映像。仅参数/主栈窗口永久布局保留。ANON_MAX_BYTES 为 USER_END - USER_BASE 的 ABI 请求上界，约 2039 MiB 首选容量单列 ANON_PREFERRED_BYTES；实际申请仍受连续洞限制。范围操作接入同一事务/门禁/退出清理，整份解除不申请新元数据。按实际接口选测，见 TESTING.md

- `SYS_ANON_MAP=0x14e` 通过 EAX 返回非零页对齐地址或 `0xffffffe0..0xffffffff` 中的错误编码。SDK `AnonMap` 返回 `u32`，用 `AnonMapStatus` 解码。返回约定变化按 TESTING.md 选测

- 用户缓冲区先核对活动 CR3、完整 VMA 覆盖和 PTE 权限，再为匿名 VMA 分配后备页。跨相邻且权限足够的 VMA 合法。匿名驻留计数为 `u32`，VMA 含子树空洞摘要，进入 i386 128 字节 slab 类；Process 只持有一份 AddressSpace。选测见 TESTING.md

- 物理页水位按全局或各池已发布页数计算。全局 LOW 和 CRITICAL 限制评分 400 的新匿名区。low 为 CRITICAL 时先按实际低端收益丢弃，再尝试搬迁低端私有匿名页，迁移结束或暂停后仍临界才回收进程。high 单独受压只触发定向丢弃。每轮最多丢弃一块区域或选择一个进程，同组其他合格成员下一轮释放。

- 负分及有效内存准备请求的进程受终止保护。Ring 3 匿名页、工作栈页与页表 OOM 进入线程内嵌请求，页表按 low 资源域恢复，不依赖全局临界。每请求实际补页至多重试 4 次；服务轮数保护按全部用户地址空间及片段几何计算，预留最多一张页表和一张数据页，取消/退出立即归还。缺页和 syscall 缓冲准备在调用栈上原地睡眠，醒来复查完整范围；对象等待复用原 WaitKey、绝对期限、通知交接及 join 占用，关闭通过预置观察索引唤醒内存子阶段，其余 OOM 沿既有 `S_NOMEM` 返回，无效映射返回 `S_INVALID`。丢弃保留预留与配额，重新落零页后 `AnonQuery` 仍返回 `S_CHANGED`，直到持锁重建并重新标记。详见 [内存契约](../../Source%20Code/docs/mm-access.md)。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 物理页分配、启动页表 | src32/mm/page.cpp:page_init / kpage_alloc_contiguous、page_internal.h:BuddyZone、src32/mm/paging.cpp:paging_bootstrap / init_kernel_page_tables | 普通镜像无窗口启动，核对启动日志 |
| 内核 slab 缓存 | src32/mm/slab.h、src32/mm/slab.cpp、src32/mm/page.h:PageFrame | 普通启动与 process 核对启动自检；页归属变更加 images、anonymous，详见 TESTING.md |
| 内核通用堆 | src32/mm/kmalloc.h、src32/mm/kmalloc.cpp、src32/mm/page.cpp:heap_page_alloc / heap_page_free | 普通启动与 process 核对大小类、清零、多页精确兜底、释放及页归属，基线见 TESTING.md |
| 用户页表、权限和线程栈 | src32/mm/paging.cpp、src32/mm/uaccess.cpp:uaccess_prepare、src32/task/process.cpp:launch_policy / alloc_user_stack | `test-memory.js images <ShellBridge 构建目录>` 7 项，其中 `paging-a` 核对只读参数页、栈间隙和线程栈复用 |
| 多用户页表与动态地址窗口 | src32/mm/paging.cpp:paging_user_map、src32/mm/vma.cpp:vma_find_gap | 同一 `images`，其中 `paging-c` 核对跨页目录映射，`paging-c-oom` 核对页表失败回滚；VMA 选址按 TESTING.md 验证 |
| 加载器与用户栈 VMA 登记 | src32/task/process.cpp:launch_policy / alloc_user_stack、src32/mm/vma.cpp | `node 'Source Code/tests/host/test-memory.js' vma '<ShellBridge 构建目录>'` 2 项（`vma --list`）；组合见 TESTING.md |
| 范围事务与配额 | mm/range.cpp、mm/address_space.cpp、task/process.cpp | `test-ranges.js <ShellBridge 目录>` 2 项（先 --list）；验证回滚、门禁及退出接管，追加规则见 TESTING.md |
| 匿名内存 | src32/task/process.cpp:anon_map / startRange，mm/range.cpp、address_space.cpp | ShellBridge 中 `run -s /boot/fstest.xqtb anon-*` 系列；范围改权与部分解除映射按 TESTING.md 选 e1 / e2 |
| 内存范围与用户复制边界 | src32/mm/e820.h、addr.h、uaccess.cpp；docs/mm-access.md | `node 'Source Code/tests/host/test-mm-boundaries.js'`；10 项，`--list` 预览；系统验收按 images / anonymous 选测 |
| 用户缓冲区校验 | src32/mm/uaccess.cpp、src32/task/process.cpp | `regression.ps1 -Suite 'files,terminal'`；3 项，含文件、目录、管道和终端的坏指针；契约 docs/mm-access.md |
| 匿名页按需分配 | src32/task/process.cpp:anon_map；mm/address_space.cpp:AddressSpace::prepare / inspect；task/scheduler.cpp:interrupt | `test-memory.js anonymous <ShellBridge 构建目录>`；7 项 |
| 高页、XQTB 与匿名内存 | src32/mm/page.cpp、src32/mm/paging.cpp、user/platform/runtime/elf/linker.ld | `tests/host/test-memory.js images <ShellBridge 构建目录>` 或 `anonymous <同一构建目录>`，各 7 项 |
| 内存回收优先级 | src32/task/process.cpp:launch_policy / SYS_RECLAIM_SCORE；src32/terminal.cpp:set_foreground | `regression.ps1 -Suite 'process,policy,shell-waits'` 14 项 + 普通启动 1 项；契约 docs/os-interface.md |
| 物理页水位与回收 | src32/mm/page.cpp:page_watermark；task/process.cpp:reclaimLowest；task/memory.cpp:serviceMemory / recoverUserPage；task/scheduler.cpp:step | `node 'Source Code/tests/host/test-memory.js' reclaim '<ShellBridge 构建目录>'` 9 项（`reclaim --list`）；OOM 恢复选测见 TESTING.md；契约 docs/mm-access.md |
| 双池水位、低端兜底与迁移 | src32/mm/page.cpp:page_watermark_low / page_watermark_high / page_alloc；src32/mm/paging.cpp:paging_user_migrate_low；task/scheduler.cpp:migrateLowPages | `node 'Source Code/tests/host/test-memory.js' pools '<ShellBridge 构建目录>'` 5 项（`pools --list`）；PTE 迁移变化加 images 7、anonymous 7、普通启动 1；契约 docs/mm-access.md |
| 分池丢弃与进程回收 | src32/task/reclaim.cpp:selectPurge、scheduler.cpp:reclaimLow、process.cpp:purgeOneRegion / reclaimLowest | pools 5、reclaim 9、purgeable 5；预算接入组合见 TESTING.md |
| 共享维护预算、候选索引与页表 present 计数 | task/reclaim.cpp、task/scheduler.cpp、mm/maintenance.h、mm/paging.cpp、mm/page.cpp | `test-maintenance.js <ShellBridge 目录>` 4 项（--list）；组合见 TESTING.md；准备/迁移/提交/清理及嵌套析构共用 256 单位；普通切片 64，单次 AVL 更新可按高度借用更大额度后立即让出，每批仍受 256 限制；普通范围由发起线程计费，退出清理可在前次派发实际时长内重复批次（无就绪线程时放宽，上限5ms）并优先服务/设备唤醒；事务门禁保护普通访问 |
| 可丢弃匿名内存 | src32/task/process.cpp:anon_purgeable / anon_lock / purgeOneRegion；src32/task/scheduler.cpp:step | `test-memory.js purgeable <ShellBridge 构建目录>` 5 项、anonymous 7、reclaim 9、process 8、shell-waits 4、普通启动 1；契约 docs/os-interface.md |
| 地址空间所有权与增强空洞搜索 | mm/address_space.h/.cpp、mm/vma.cpp、task/process.cpp、mm/uaccess.cpp | anonymous 7、e2 6、普通启动 1；同一所有者贯通加载/触页/恢复/回收，追加规则见 TESTING.md |
| 分配失败注入 | src32/mm/test_fault.cpp | 仅 ShellBridge 构建含此后端，由只读探针绑定页目录后定向注入；契约 docs/mm-access.md |
