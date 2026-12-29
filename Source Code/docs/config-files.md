# PAVONIS 用户配置文件约定（.conf v1）

目前的正式调用者是 pvsh。新增用户配置请复用 [config.h](../user/config.h) 的逐行解析器，单独定义业务字段、默认值、错误和刷新动作。用户配置存放在可写数据卷的 `/home/user/config/`。从任意工作目录访问同一文件。系统根卷只读，此约定不引入 /etc 或系统范围的配置服务。

## 文件语法

- 整份文件最多 4096 字节，注释和换行也计入。读取时多探测一个字节，不能截断后当作成功。支持 LF、CRLF 和没有结尾换行的末行。
- 以第一个 `#` 为界丢弃行尾，忽略空行、纯注释行。其余行恰有一个 `=`。键和值两端只去掉 ASCII 空格和 Tab，均不能为空。没有引号、转义、续行、变量展开、命令执行或 include。
- `config::parse(data, size, accept)` 把两个只读 Field 和从 1 开始的原始行号交给回调。Field 借用输入缓冲区，按长度访问，不能当作以 NUL 结尾的字符串保存。回调成功返回 nullptr，失败返回稳定的原因字符串。Result 的 row 为 0 表示文件级问题。
- 调用者从默认值构建临时表，在回调里检查允许的键、重复与值域。任何错误拒绝整份文件，报告路径、原因及适用行号。全部成功才替换当前表。空文件恢复默认值。新增字段同步更新模板、帮助、文档和测试。

## Shell 配色

### 在系统内修改颜色

1. 在 Shell 输入 `help colors` 查看用法和色样。第一次执行 `colors init` 生成模板。已有文件直接进入下一步。
2. 输入 `edit ~/config/colors.conf`。用 Ctrl+W 搜索 `prompt=`，回车定位。把原来的 `prompt=lightgreen` 改成 `prompt=yellow`。同一键只写一次，不能把新值追加到模板末尾。
3. 按 Ctrl+S 保存，确认底行出现 `Wrote` 后按 Ctrl+X 退出。回到 Shell 执行 `colors reload`，屏幕清空，提示符立即变黄。用 `colors` 查看当前生效值。
4. 若看到 `~/config/colors.conf:12: duplicate key`，用 `edit +12 ~/config/colors.conf` 跳到第 12 行，删除重复项或在行首加 `#`，保存后重新加载。

### 加载和恢复

首次初始化按需创建目录，用要求目标不存在的 Stage 发布并提交模板。失败不会覆盖已有文件。若已发布但持久化失败，文件可能已可见，请先检查内容。启动缺文件静默使用默认值，其他读取或解析错误提示后使用默认值。手动 reload 失败保留当前配色和屏幕。成功的 reload 和 `colors reset` 都清屏一次，保留上下键历史。reset 只影响本次会话，重启再读磁盘。无文件监视。

下面是可以替换整个文件的最小配置。未写出的键使用内置默认值。示例注释中的额外等号会被忽略。

```ini
# 0-7: black blue green cyan red magenta brown lightgray
# 8-15: darkgray lightblue lightgreen lightcyan lightred lightmagenta yellow white
background=blue
prompt = yellow  # example: prompt=green
text=white
```

键和值区分大小写，只接受下表的小写拼写。背景限前八色，前景可用全部十六色。同色合法，若看不清可直接键入 `colors reset` 并回车。

| 键 | 默认值 | 作用 |
| --- | --- | --- |
| text | lightgray | 正文、未知命令 |
| background | black | Shell 背景 |
| prompt | lightgreen | pvsh 和提示符 |
| path | lightcyan | 提示符内的目录 |
| command | lightgreen | 命令表中的命令和别名 |
| argument | lightgray | 参数与重定向目标 |
| option | lightcyan | 选项，直到独立的 -- |
| string | yellow | 引号及引号内文字 |
| variable | lightmagenta | 可展开的变量与 $? |
| operator | white | 管道、重定向、条件连接等 |
| error | lightred | Shell 诊断与失败通知 |
| warning | yellow | 暂停通知 |
| success | lightgreen | 创建成功、作业完成 |

启动时的 PAVOSHELL 字符画使用固定颜色，字母外圈 green，内圈 lightblue，字母 O 的外圈 lightgreen，只有背景跟随配置。背景为 green 时，外圈全部改用 lightgreen。

## 实现边界

[shell_colors.h](../user/shell_colors.h) 维护名称、索引和默认值，[shell_color_io.h](../user/shell_color_io.h) 负责读写。纯展示的 `colors` 可以重定向或作为前台管道首段，带参数的管理命令仅在前台单独运行。终端样例用独立色块展示 16 色，名称随正文色，文件和管道只输出文字。

普通 conhost 用 `shell-write-color` 请求彩色 Shell，保留原来的纯文本会话。pvsh 仅对终端输出发送自身生成的 SGR，用户文本仍经 shell_write 过滤。文件、管道、合流后的文件、独立程序、edit 及硬件调色板不接收这份配置。

[shell_highlight.h](../user/shell_highlight.h) 在原始字节上复用 shell_lex 的编辑模式，不查询环境或搜索 PATH。样式仅存在于 [编辑帧](shell-editing.md)，不得插入历史、补全、argv 或重定向数据。conhost 不读配置，也不猜测语法。更改规则时按 [选测指南](../tests/TESTING.md) 验证宿主解析、VGA 属性、错误回滚及冷启动。
