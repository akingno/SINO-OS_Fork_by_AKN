# 开机文字 Shell

普通 conhost 以 `shell-write-color` 启动 pvsh。交互 pvsh 独立加载 colors.conf 与 aliases.conf。别名更新只改变命令查找、补全和高亮，保留屏幕与原始历史。配置仅由 pvsh 读取，详见[用户配置](config-files.md)。[TerminalEditV3](shell-editing.md) 按原文字节区间绘制，编辑层单独保存空白区背景，前台交接恢复默认属性。暂停程序已有的屏幕内容仍可随输出滚入历史。

普通镜像使用 BIOS VGA mode 3（80×25），内核启动唯一受信任的 `conhost.xqtb`。
conhost 创建文本会话、取得 `/` 根目录授权并启动 PROCESS_STRICT、caps=0 的 `pvsh.xqtb`。
pvsh 在 `/home/user` 启动，直接创建 gcmd 或显式路径、PATH 搜索选出的程序。整组成员清理完成后内核恢复 Shell 前台。
有运行或暂停作业时，exit 和 Ctrl+D 首次只提醒，再次请求才退出。其他命令会重置确认。Shell 退出时，conhost 关闭旧会话、清理观察句柄，再启动新会话。
内核init线程等待conhost完整清理后重新启动；存活不足100 tick或启动失败时，先阻塞100 tick。正常存活期间不轮询、不周期唤醒。

SYS_CONSOLE 只允许内核专门启动的 conhost 使用。程序路径相同、从可写文件复制或严格启动均不能获得屏幕/键盘权限。
conhost 可读取解码按键、提交固定尺寸文字帧，并阻塞等候终端工作。用户页校验与进程隔离继续有效。
ShellBridge 测试镜像不自动启动 conhost/pvsh，保持原有进程槽、句柄和终端资源基线。

## 逻辑屏幕和设备帧

`user/platform/services/conhost/terminal_model.h` 按流解码 UTF-8，维护折行、滚动和光标。每个 TerminalCell
由 u32 码点、两个 u8 颜色索引（默认前景 7、背景 0）和 u16 属性组成。
非 ASCII 标量仍占三格，后两格码点为 0、属性位 0 为 1，其余属性位为 0。
128×120 个单元占 120 KiB。模型和单行编辑备份都在 conhost 的静态存储区。

`terminal_edit_model.h` 保存预览的锚点、解码状态及从锚点到底部的已有行。通常只复制一行（960 字节），光标上移时可使用静态预留的 35 行。
新输出先撤下预览，整批写完后重画。普通流不需要编辑帧。滚屏时末行固定显示光标所在行。
`terminal_model_visible` 返回只读行，模型发生修改后须重新取行。

`console_view.h` 把可见区转换为 80×25 的 ConsoleFrame，单元仍为 u16。
低字节为可打印 ASCII、替代问号或续格空格。高字节的低四位为前景色、高四位为背景色。内核初始化 VGA 属性控制器时关闭闪烁，让最高位表示亮背景，原样保留 0x00 黑字黑底。
光标位置 0–1999，2000 表示隐藏。渲染不修改历史、编辑数据和文件。

## 屏幕控制和颜色

conhost 增量解析应用输出的 ESC（0x1B）和 `[` 前缀（CSI），保留跨读取状态。只操作实时可见区。滚动历史和 Shell 命令历史不受 CSI 清屏影响。

| CSI 后缀 | 语义 |
| --- | --- |
| `行;列H` | 行列从 1 开始，省略或 0 取 1，越界限制在可见区 |
| `nA`、`nB`、`nC`、`nD` | 上下右左，省略或 0 移动 1 格，边界停止 |
| `2J` | 以当前颜色清除可见区，光标保持原位。另发 `H` 归位 |
| `K`、`0K`、`2K` | 清除光标至行尾（含当前格）或整行，保留光标 |
| `?25l`、`?25h` | 隐藏、显示光标 |
| `m`、`0m`、`39m`、`49m` | 默认浅灰黑底、全部复位、仅前景复位、仅背景复位 |
| `30–37`、`90–97`、`40–47`、`100–107` 加 `m` | 标准前景、亮前景、标准背景、亮背景。ANSI 顺序映射为 VGA 0、4、2、6、1、5、3、7，亮前景和亮背景均加 8 |

每个 CSI 含前缀及终止字节最多 32 字节、8 个参数，每项 0–9999。空参数按 0 处理。SGR 以分号组合，遇到不支持的值整条不生效。未知或超限 CSI 丢弃至首个 0x40–0x7E 终止字节，新的 ESC 重新开始，控制字节和非 ASCII 切回文本解码。ESC 后跟非 `[` 可打印字符显示问号和原字符。编辑帧使用独立文本路径，不补全或执行 CSI。

pvsh 和 gcmd 在终端输出端把除 LF、TAB 外的 C0 字节及 DEL 替换为问号。提示符路径清理所有 C0 和 DEL。文件与管道保留原字节，tee 只清理终端副本。直接使用标准流的应用可主动发送控制序列，展示不可信文本时也须清理。当前不解析 OSC、RGB 或 256 色。

## 键盘和会话

控制会话由 TerminalCreate 按需创建，持有两页输入输出缓存、终端元数据及控制对象。最后一个控制端关闭触发挂断，客户端与作业引用全部释放后摘链。扩容受内存、对象和持有者句柄预算限制，独立会话不授予物理键盘权限。

键盘使用 US 布局，提供 ASCII 输入。IRQ 单生产者先解码，再将有效键送入 KeyboardQueue。原始扫描码环的 128 槽可用 127 项，现用 1 KiB 保存 512 个 16 位键。无符号生产与消费计数之差区分空满，容量须为二次幂。满时丢弃新键并饱和计数，仍处理修饰键释放及扩展前缀。
方向键、历史、Tab、退格、Ctrl+C 取消、Ctrl+D EOF 使用现有 Shell/终端机制。
文字屏幕仅支持 ASCII，其他 Unicode 字符显示为问号；文件内容和 UTF-8 文件名不会被改写。
输入背压S_AGAIN时保留当前按键，暂停继续取键；模式拒绝S_INVALID或容量拒绝S_LIMIT时丢弃该键，不能退出设备服务。不存在无限输入队列。
每轮最多排出4 KiB输出，纯输出在同一tick内合并重画；按键变化和编辑帧立即显示。

`SYS_CONSOLE` 的操作 2 接收 24 字节请求，六个 `u32` 依次为控制句柄、兴趣掩码、
根 Shell 完成句柄、保留零、待投递的输入类型和值。位 0、1、2、4 分别等待键盘、
待投递输入可重试、输出或编辑帧、根 Shell 完成。位 3 和 5 已退役，未使用的字段填零。
每次交接清空已提交输入和事件，递增 TerminalInfo.input_epoch，末代 0xffffffff 永久挂断。conhost 对单键使用 TERM_FEED_INPUT（25），控制句柄、buffer=0、bytes=期望代次、value=TERM_TEXT/KEY/EOF、extra=单字节/键值/零。内核在投递时核对代次，S_CHANGED 表示废弃该键。包括 ORDERED 在内的 S_AGAIN 保留单键，等待可重试，不提前消费下一键。批量文本与无代次绑定的控制请求仍用 TERM_FEED。
位 0 和位 1 互斥，位 1 使用 `TERM_TEXT`、`TERM_KEY`、`TERM_EOF` 或 `TERM_CANCEL`。

就绪返回 `S_OK`，调用方继续使用原接口消费。非法参数、无效句柄、权限拒绝、
会话关闭和已有等待者分别返回 `S_INVALID`、`S_BADHANDLE`、`S_DENIED`、
`S_CLOSED`、`S_BUSY`。每个会话允许一个控制端等待，PS/2 键盘由一个控制端订阅。
内核在同一关中断边界检查条件和入队，重试使用入队时的请求快照。
`pvsh` 发布编辑帧后阻塞等候 ACK，`conhost` 按输出、编辑帧、显示确认的顺序处理。

可写 Shell 的修改命令在成功返回提示符前，通过 DirectoryCommitV2 提交所在 ext2 卷的数据、元数据并刷新设备。发布成功但提交失败时报告未确认持久化，不回滚已发布内容，不提供手动 sync。取消后的私有对象通过有界回收释放；中断或设备失败的未完成操作不承诺成功保存，非清洁盘交由宿主离线检查。

## 验证

先 `dev.ps1 -BuildOnly`，然后：

```powershell
node 'Source Code/tests/host/test-console.js' --list
node 'Source Code/tests/host/test-console.js' 'Build Output/dev/runs/<普通构建编号>'
```

追加 `--sdk`（先 `--list --sdk`）运行 7 项前台应用检查。私有盘加入 screenqa，核对正常退出、故障、强制取消、跨命令解析边界、暂停后自动重绘、按键接管与输入拥塞。ORDERED 队列满时 conhost 丢弃新到普通键，继续取键以便 Ctrl+Z 仍能暂停。交还后光标右边或下方有内容时，将提示符移到最后一行正文下方。

追加 `--persistence`（预览为 `--list --persistence`）运行 3 项：console.persist-create、console.persist-update、console.persist-delete。专项不发送 sync，在创建/追加/改名/删除后直接停止 QEMU，再使用同一私有盘启动，核对字节、路径及删除结果。

9 项固定 ID：console.autostart、console.edit-history、console.workspace、console.cancel、console.ascii-input、console.restart、console.scrollback、console.scroll-input、console.scroll-output。
专项使用独立无窗口 VM 和空白私有盘，通过 QMP 发送 PS/2 按键、读取 0xb8000 的文字字节。
报告及日志在构建目录 console-* 下。该专项独立于统一注册表。

## 键盘滚屏与彩色显示

Shift+PageUp / Shift+PageDown 每次移动 23 行（历史区域为 24 行，保留一行重叠），最多保留 128 行。
普通 PageUp/PageDown 继续传给前台程序。浏览时新输出保持原视口；最早历史被覆盖时夹紧到仍保留的内容。
输入行平常保持自然位置，不足 25 行时不强制置底；浏览历史时将当前输入光标所在的那一行固定到第 25 行，光标继续可见。
长输入的其他折行保留在历史中。普通输入或编辑键先返回当前输入位置，再交给 Shell；Ctrl+C / Ctrl+D 的原有行为不变。
Shell 的 clear（cls）、pavoshell、成功的配色重载或重置以及 Ctrl+L 复用清屏编辑帧，重置显示历史与滚动位置。Ctrl+L 同帧重画当前输入与光标，命令先提交空帧并等待确认，再输出后续内容。pavoshell 和首次进入共用欢迎画面，首次进入保留磁盘提示。命令历史独立保留。全屏应用继续使用 Screen.clear() 擦除可见区，另用 move(0,0) 归位。conhost 管理历史和输入视图，内核提交字符及颜色。早期启动和 panic 保持单色。

conhost不解释Ctrl+C，只上报TERM_KEY/value3；终端按PROCESSED位取消整组或交付原始按键。pvsh 持有组长观察句柄并用 WaitJob 等待整组清理，conhost 只观察根 Shell 完成。见[job-control.md](job-control.md)。

审计补充入口：`test-console.js <普通目录> --audit`共5项，使用hash登记的私有conaudit/outaudit替换；仅私有conhost将Ctrl+R映射为退出。`--oom`和`--oom-large-shell`各1项，1012 MiB私有VM，后一项Shell先驻留750 MiB；验证OOM提示、原会话与后续命令。预览使用`--list`加相同选项，原始启动镜像和正式数据盘不改写。

10.2 C 正式：ConsoleOp::WorkspaceStatus=3 仅允许既有可信 conhost，两个参数必须为零，返回数据挂载状态。不改普通进程权限。控制台显示只读回退原因并说明文件未被擦除；输入 S_NOMEM 拒绝当前键并记录日志，保持会话存活。

## 前台交还

暂停或最后一个前台成员结束时，内核在当前输出尾部标记交接位置。4096 字节队列有 4097 个间隙，按循环下标使用 129 个 u32 存放标记。满队列仍能记录交接。相邻且没有字节隔开的标记合并，后台输出按写入顺序保留。

conhost 用 TERM_DISPLAY 读取。遇到 S_CHANGED 时清除未完成的 CSI 与 UTF-8、恢复默认颜色和可见光标，保留已显示的单元、历史与用户滚屏位置。下一次读取才取得新输出。编辑帧等待此前的交接完成，连续命令无需等待提示符。应用退出不会重新创建 Shell。

## 后台输出与行编辑

conhost 在输出前收起编辑行，保留输出解码状态，并在输出后恢复编辑内容和光标。提交编辑请求时记录当时排队的输出字节数，排完这部分后先处理编辑请求，避免连续写入阻塞键盘回显。
