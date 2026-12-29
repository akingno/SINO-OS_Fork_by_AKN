# 终端 SDK 的交互探针

仅在 13.6 的屏幕和输入或 13.7 的前台交接变化时启用。screenqa 通过
tools/user-programs.js 明确编译，测试只将其加入本轮普通构建的私有启动盘。
正常镜像不提供此命令。仓库根运行以下命令。

```powershell
node 'Source Code/tests/host/test-console.js' --list --sdk
powershell -NoProfile -ExecutionPolicy Bypass -File .\dev.ps1 -BuildOnly
node 'Source Code/tests/host/test-console.js' '<本轮普通构建目录>' --sdk
```

共 2 项，核对文字、方向、退格、EOF、正常离开以及重定向和后台拒绝。
结果在 Build Output/dev/runs/<本轮普通构建目录>/console-*/console-report.json。
13.7 验完异常交接后将独有断言并入稳定控制台测试，移除临时登记及重复探针。
