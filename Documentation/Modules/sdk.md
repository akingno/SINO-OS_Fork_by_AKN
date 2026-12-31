# 用户 SDK 与应用构建

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

开发镜像中的 /installed 见 [执行来源](../../Source%20Code/docs/file-objects.md#installed-execution-view)。启动依赖 StartupVector 的应用使用 pvsh，私盘 RunSession 只提供旧式 CliInfo。涉及执行来源时选 test-installed.js 5 项。

先区分构建工具、程序入口与运行库。新增应用从 apps/ 和应用开发指南开始。

## 阅读入口

先对照[用户态平台边界](../../Source%20Code/docs/user-platform.md)。新增公开头的传递依赖时，核对独立构建输入与批量构建，避免只在系统源码齐全时才能编译。

相关文档按需查阅。[app-dev-guide](../../Source%20Code/docs/app-dev-guide.md)、[mm-access](../../Source%20Code/docs/mm-access.md)、[os-interface](../../Source%20Code/docs/os-interface.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`tools/build-xqtb.js`](../../Source%20Code/tools/build-xqtb.js)
- [`tools/build-user.js`](../../Source%20Code/tools/build-user.js)
- [`user/platform/runtime/elf/entry.asm`](../../Source%20Code/user/platform/runtime/elf/entry.asm)
- [`user/platform/runtime/elf/linker.ld`](../../Source%20Code/user/platform/runtime/elf/linker.ld)
- [`user/platform/runtime/runtime.cpp`](../../Source%20Code/user/platform/runtime/runtime.cpp)
- [`user/platform/include/sdk.h`](../../Source%20Code/user/platform/include/sdk.h)
- [`user/platform/runtime/heap.h`](../../Source%20Code/user/platform/runtime/heap.h)
- [`src32/task/xqtb.h`](../../Source%20Code/src32/task/xqtb.h)

## 何时查看其他模块

修改系统调用转 [系统调用与权限](abi.md)。改映像地址、用户栈或按需装页转 [内存管理](mm.md)。改变进程启动参数转 [进程、线程与调度](task.md)。

## 开发约束与补充说明

独立 `build-xqtb.js` 每次打印新的 `Build Output/dev/runs/xqtb-<编号>/apps/<目标>/`，批量目标为 all。系统镜像构建仍显式使用受构建锁保护的 build32/user。见[输出目录](../Development.md#build-output)。

- 构建与加载只支持 Pavonis ELF32，映像位于参数页之前，链接基址 `0x40000000`。主栈预留 1 MiB，工作栈默认 16 KiB、可选 4 KiB–1 MiB 页对齐长度，两类栈创建时只填栈顶一页，其余按需填充，下方均有 16 KiB 无映射 Guard VMA。主栈顶为 `0x80105000`，主栈与整页 BSS 均按需补零，不占匿名/工作栈共享配额。主栈与 BSS 验证并入 test-xqtb-system.js，稀疏驻留由 images 覆盖，先 --list，选测见 TESTING.md；工作栈使用 AddressSpace 动态空洞及低区回退。拒绝不支持的 Note 版本与资源回收由 process 专项覆盖

- `tools/build-user.js` 为内置 Ring 3 C++ 程序及 SDK 运行时启用 Clang `-fstack-clash-protection`。编译选项变更时，核对 4 KiB 逐页探测指令，运行线程、进程与 Shell 等待、普通控制台共 29 项，映像边界变化加 images 7 项，详见 TESTING.md

- SDK 堆提供 16 字节对齐，1–4080 字节使用 64 KiB slab，更大请求独立映射。每进程最多缓存 4 个 hot 和 12 个 cold 空 slab，预留失败时优先归还 cold 映射。契约见 [mm-access.md](../../Source%20Code/docs/mm-access.md#用户态堆)

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| 11.4 XQTB | tools/build-xqtb.js、tools/xqtb/、user/platform/runtime/elf/、src32/task/xqtb.h、apps/；docs/app-dev-guide.md | `node 'Source Code/tests/host/test-xqtb.js'` 10 项。ShellBridge 构建使用 test-xqtb-system.js 11 项，均先 --list |
| 用户态 slab 分配器 | user/platform/runtime/heap.h | `node 'Source Code/tests/host/test-user-heap.js'`；20 项，先 `--list` 预览 |
| SDK 堆与线程同步 | user/platform/runtime/runtime.cpp、user/platform/include/sdk.h | `node 'Source Code/tests/host/test-memory.js' heap '<ShellBridge 构建目录>'`；7 项，先 `heap --list` 预览；选测组合见 TESTING.md |

单目标 SDK 隔离见[用户态平台边界](../../Source%20Code/docs/user-platform.md)。运行 `node "Source Code/tests/host/test-xqtb.js" --list` 预览 10 项，去掉 --list 执行。reproducible 同时对照 hello、pvsh、gcmd、edit 和 conhost 的单目标与批量结果。

16.1a 使用 tools/build-xqtb.js --export-sdk 导出快照，用目标名配合 --sdk、--apps 和可重复的 --requires 构建独立应用。tools/user-programs.js 的 bundled 决定随附应用。tools/build-user.js、build-image32.js 与 tools/dev-run.js 共用系统目标选择。命令和制品见[开发指南](../../Source%20Code/docs/app-dev-guide.md#选择-sdk-与独立应用)。选测见[测试指南](../../Source%20Code/tests/TESTING.md)的 16.1a。
