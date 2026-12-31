# Pavonis OS 源码 — AKN Fork

本目录是 Pavonis OS AKN fork 的唯一开发源码目录。基于上游 [SINO 0.10 / SysBASIC 0.3.0](https://github.com/SkysoftStudio-Felix/SINO-OS)（`bf0cad1`），主要改动集中在内核内存管理、进程隔离和用户态 Shell。

开发时从[模块导航](../AGENTS.md#模块导航)查找相关文档、源码和测试。编写应用先看[用户态平台边界](docs/user-platform.md)。

## 目录结构

```
src32/                内核（C++17 + x86 汇编）
  mm/                 内存管理（page, slab, kmalloc, paging, kmap, vma, address_space, range, uaccess）
  fs/                 有界块设备、只读内存设备与 ext2 后端
  vfs/                节点引用、挂载、路径、授权、v2 文件接口与回收
  lib/                内核工具库（kstring.cpp）
  loader.asm          引导加载器
  kernel.cpp          内核主入口
  task/               进程、线程、调度及 C ABI 桥接
  sync/               单核短临界区与同步接口边界
  panic.cpp           panic 与停机处理
  api.h               系统调用编号与用户态共享结构
  boot-layout.h       MBR 硬盘启动布局（NASM/C/JS 共用）
user/                 Ring 3 用户态程序
  platform/
    include/          SDK 公开头与头文件组件
    runtime/          运行库、堆和 elf/ 入口及链接脚本
    lib/              系统程序共用的内部实现
    services/conhost/ 文字控制台服务与私有设备接口
  shell/              PavoShell 主程序与作业、解析、重定向
  commands/           gcmd 与命令定义
  editor/             edit 全屏编辑器
disk32/               启动卷文档与示例
tools/                构建、发布与共享开发工具
  build-user.js       用户态程序构建
  qmp.js              QEMU 控制接口
  shell-test.js       Shell 命令通道测试
tests/                宿主套件、Ring 3 测试探针与测试辅助模块
  host/               宿主测试脚本（test-boot.js、test-*-waits.js 等）
  guest/              Ring 3 客户机测试程序（编译为 .xqtb）
  support/            共享夹具与用例数据
docs/                 技术契约文档
  architecture.md     系统架构
  os-interface.md     系统调用接口
  boot-image.md       启动镜像布局与扩展
  user-shell.md       Shell 契约
  file-objects.md     文件对象与目录授权
  stream-pipes.md     管道接口
  terminal-sessions.md  文本会话后端
  app-dev-guide.md    应用开发指南
  testing.md          构建与测试说明
```

默认运行配置为 **4 GiB RAM、单核**，目标为约 1–2 GHz 的单核 PC。32 位非 PAE 根据 E820 管理 4 GiB 以下的可用页，不保证全部安装内存可用。

## 构建

日常开发使用仓库根目录的 `启动开发版.cmd`，它调用 `dev.ps1` 完成编译、生成 PAVONIS.img 并启动 QEMU。

只编译不启动：

    powershell -NoProfile -ExecutionPolicy Bypass -File ..\dev.ps1 -BuildOnly

内核与用户程序共用 WSL Debian 的 Clang，用户程序另需 LLD、NASM 和 LLVM 19，另需 tar、bash 和libc++-19-dev, libc++abi-19-dev, libclang-rt-19-dev, libunwind-19-dev，详见[应用开发指南](docs/app-dev-guide.md)。Windows 侧需要 Node.js、tar、LLVM-MinGW 和源码中包含的 NASM 3.02。运行虚拟机还需 QEMU。工具链安装位置与[默认目录](../Documentation/Development.md)不同时设置 `PAVONIS_LLVM` 环境变量；QEMU 不在 PATH 时设置 `PAVONIS_QEMU_DIR`。内核与用户程序使用 freestanding C++17，关闭异常和 RTTI，不依赖宿主 C++ 运行库。

构建产物输出到 `Build Output/dev/runs/<构建编号>/`。

## 当前运行方式与内存管理

远程开发版已在 HP Compaq 6730b 上测试。用 USB 转 RS-232（DB9 母头）线连接 Windows 主机与 HP 的 COM1 后，可通过 PowerShell [执行 PavoShell 命令、上传和下载文件](../Documentation/Serial-Remote.md)。

普通镜像优先进入 [VBE 1280×800 彩色文字控制台](docs/framebuffer.md)（160×50），开机加载时按住 Shift 可强制回到 VGA 80×25，由 Ring 3 的 conhost 和 pvsh 提供交互。Shift+PageUp / Shift+PageDown 浏览历史，浏览期间保留视口和底行输入。输入 `help` 查看命令，`help edit` 和 `help colors` 分别说明[文件编辑](docs/editor.md)与[用户配色](docs/config-files.md)。

内存子系统通过 E820 解析、动态页状态元数据、分阶段页发布和 kmap 管理 4 GiB 地址范围内的可用物理页。内核直接映射上限为 1 GiB，用户页优先从高页分配；每进程独立页表、栈保护页和用户复制校验提供隔离。匿名区按需分配零页，SDK malloc/free 使用匿名映射；XQTB 使用参数页下方的 1 GiB 映像窗口。

低端直接映射采用 VA == PA。低端和高端物理页由 buddy 页池管理，内核小对象使用 slab 缓存。用户映射登记在各进程的 VMA 树中，匿名内存支持范围改权与部分解除映射。接口边界见 [mm-access.md](docs/mm-access.md)。

## 测试

先读 [模块选测指南](tests/TESTING.md)，按改动选择相关测试。以下命令从仓库根目录执行：

```powershell
.\regression.ps1 -Suite process -List
.\regression.ps1 -Suite process
.\regression.ps1 -Suite persistence   # 4 项独立持久化检查
```

可用 `regression.ps1 -Suite process`、`-Suite files` 或 `-Suite 'policy,files'` 独立选择与组合功能。

文字控制台先运行 `dev.ps1 -BuildOnly`，再将本次普通构建目录传给 `node 'Source Code/tests/host/test-console.js'`（9 项）。ShellBridge 镜像用于独立命令与接口验证，不自动启动控制台 Shell。

运行前可用 `regression.ps1 -Suite process -List` 查看固定 ID 和数量；重复选择自动去重。压力恢复循环使用 `-Suite stress`（9 项）。完整入口清单见 [当前测试目录](docs/test-catalog.md)。

详细说明见 [docs/testing.md](docs/testing.md)。

## 技术参考

- [系统架构](docs/architecture.md)
- [系统调用接口](docs/os-interface.md)
- [内存访问契约](docs/mm-access.md)
- [进程与同步模块](docs/task-subsystem.md)
- [文字控制台](docs/text-console.md)
- [启动镜像布局](docs/boot-image.md)
- [应用开发指南](docs/app-dev-guide.md)
- [Shell 契约](docs/user-shell.md)

## 许可

见 [LICENSE](LICENSE)、[SOURCES.md](SOURCES.md) 和 [Documentation/Licenses](../Documentation/Licenses)。
