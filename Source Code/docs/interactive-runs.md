# Shell 如何创建前台作业

conhost 持有设备权限和终端控制句柄。它用 `CreateProcess` 启动根 pvsh，传入 control 和单一根目录。内核在发布首线程前安装终端主客户端、三个标准流和目录句柄。pvsh 退出时，conhost 关闭会话并启动新会话。

## 从输入到下一次提示符

```mermaid
sequenceDiagram
    participant H as conhost
    participant S as pvsh
    participant K as 内核
    participant J as 命令及后代
    H->>K: 创建会话和根 pvsh
    K->>S: 运行 Shell，前台模式 0
    H->>K: 投递按键
    K->>S: 唤醒输入等待
    S->>K: CreateProcess(job=PROCESS_NEW_JOB)
    alt 构建失败
        K-->>S: 返回错误，保留原前台
    else 创建成功
        K-->>S: 返回 WAIT 和 PID，主线程仍停放
        S->>K: ContinueJob(pid, PROCESS_FOREGROUND)
        K->>J: 切换前台为作业组，主线程就绪
        S->>K: WaitJob(WAIT)
        loop 作业运行期间
            J->>K: 写终端
            K->>H: 唤醒输出等待，由 conhost 排空
        end
        J->>K: 正常退出、故障、Ctrl+C、挂断或内存回收
        K->>K: 最后成员清理完成，向存活的 Shell 归还前台
        K-->>S: 返回组长完成记录
        S->>K: Close(WAIT)，写命令成功后提交目录
    end
    S->>H: 通过终端发布下一帧提示符
```

图中放行后两条线程可交错执行。命令先退出也能读取完成记录。挂断时整个会话结束，由 conhost 监督重启。创建、放行和整组完成是三个不同的时刻，详见[前台作业](job-control.md)。

## 作业组长的进程结构与生命周期

下图以 pvsh 执行 `/boot/hello-fixture.xqtb one two` 为例。绿色表示父进程，黄色表示新建的进程和线程。内核用 XQTB 建立新的地址空间，父进程只传递创建规格中指定的资源。

```mermaid
flowchart TB
    subgraph user["用户态"]
        S["pvsh · 父进程"]
        P["CreateProcess<br/>映像路径、参数、标准流"]
        R["取得 WAIT 句柄和完整 PID"]
        F["ContinueJob · 前台放行"]
        W["WaitJob · 等待整组完成"]
        S --> P
        R --> F --> W
    end
    subgraph kernel["内核态"]
        T["tracked_launch<br/>准备完成记录与 WAIT 句柄"]
        L["launch_policy<br/>新页目录 · 读取 XQTB · 建主栈 · 绑定终端"]
        X["撤销资源和作业预留"]
        C["提交 PID · 登记组长与会话"]
        B["新的主线程<br/>parked · 尚未执行"]
        A["父 Process<br/>pid · sessionId · sessionManager"]
        D["子 Process<br/>parentPid · sessionId · sessionManager<br/>group_id = 自己的 pid"]
        M["独立的 space、handles 和线程列表<br/>completion_object 指向完成对象"]
        Q["就绪队列"]
        U["运行"]
        V["阻塞"]
        E["Terminating · 内核调用解栈"]
        G["Cleaning · 分批释放资源"]
        H["发布进程完成记录<br/>作业成员数减一"]
        I["整组清理完成<br/>归还前台并通知等待者"]
        T --> L
        L -->|构建失败| X
        L -->|全部准备成功| C
        C -->|发布| B
        C --> D
        A -.->|父子及会话关系| D
        D --- M
        B --> J["解除停放"]
        J --> Q
        Q -->|调度| U
        U -->|时间片耗尽| Q
        U -->|等待资源| V
        V -->|被唤醒| Q
        U -->|退出或故障| E
        K["Ctrl+C 取消前台组 · 会话挂断 · 内存不足回收"] --> E
        E --> G --> H
        H -->|最后一个成员| I
    end
    P --> T
    B -->|内核返回| R
    F -->|切换前台| J
    X -->|返回错误| S
    I -->|组长结果| W
    classDef parent fill:#dcefc7,stroke:#548139,color:#162d0e
    classDef child fill:#ffecaa,stroke:#be8a16,color:#382900
    classDef api fill:#ffdfc2,stroke:#ba712f,color:#422000
    class S,A,R parent
    class D,M,B,U child
    class P,F,W api
```

按 Ctrl+Z 可暂停处于处理输入模式的前台作业，WaitJob 会先报告暂停。组长先退出时，内核保留其完成记录，后代仍占有前台。最后一个成员完成清理后，`WaitJob` 返回组长结果。挂断或内存回收也可能发生在主线程仍停放时，未放行的作业无需先运行才能清理。

## 授权与退役接口

只有会话根 Shell 能发起新前台作业。它通过 FS_AT_CWD 解析映像，用 DELEGATE 下授命令所需的目录权限。外部程序继承根目录、当前目录快照与环境。含斜杠的路径直接执行，裸名按 PATH 搜索，默认先查 `/boot` 再查 `/apps`。

终端操作 12–16 永久返回 `S_INVALID`，SDK 已删除相关结构与封装。创建结构保留原位置的 request_id，所有调用必须填零。功能检测沿用 `FEATURE_FOREGROUND_JOB`，旧代理没有独立功能位。ConsoleWait 保留 24 字节布局，详见[文字控制台](text-console.md)。

conhost 启动并监督 pvsh，pvsh 直接创建前台命令，内核在整组结束后归还终端。
