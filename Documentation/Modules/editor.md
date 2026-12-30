# 全屏编辑器

[开发总纲](../../AGENTS.md) · [按模块选测](../../Source%20Code/tests/TESTING.md)

先分清文本内容、光标状态和屏幕视口。Document.layout 接受至少 16×3 的视口，末行为状态栏。Resize 和 Resume 共用重排入口，小视口只显示提示并等待恢复或退出。字节位置与逻辑列转换见 editor_document.h 和 src32/terminal_cells.h。保存失败时保留可编辑内容，验证原文件与发布结果。

## 阅读入口

相关文档按需查阅。[editor](../../Source%20Code/docs/editor.md)、[terminal-sdk](../../Source%20Code/docs/terminal-sdk.md)。

下列路径相对 `Source Code/`，`../` 指向仓库根目录。

- [`user/editor/edit.cpp`](../../Source%20Code/user/editor/edit.cpp)
- [`user/editor/editor_document.h`](../../Source%20Code/user/editor/editor_document.h)
- [`user/editor/editor_history.h`](../../Source%20Code/user/editor/editor_history.h)
- [`user/platform/include/replacement.h`](../../Source%20Code/user/platform/include/replacement.h)

## 何时查看其他模块

重绘或恢复协议转 [控制台、终端与键盘](terminal.md)。Stage 与提交语义转 [VFS 与文件接口](vfs.md)。

## 任务与验证

按改动选择对应行，运行前查选测指南。PowerShell 命令从仓库根目录执行。

| 任务 | 起读文件 / 符号 | 对应验证入口 |
| --- | --- | --- |
| edit 编辑器 | user/editor/ 下的 edit.cpp、editor_document.h、editor_history.h，共用 user/platform/include/replacement.h，契约 docs/editor.md | test-editor.js 16、普通 test-console.js --edit 11；保存故障 test-edit-commit.js 1，均先 --list，组合见 TESTING.md |
