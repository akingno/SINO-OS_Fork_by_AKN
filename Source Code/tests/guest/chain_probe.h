#pragma once
template<class Command>
static void checkChain(Command& command,int directory) {
  auto contents=[&](const char* name,const char* expected) { expectShellFile(directory,name,expected); };
  command("echo $?\n","0\n");
  command("echo ok || echo skip && echo next\n","ok\nnext\n");
  command("missing_cmd && echo no || echo $?\n","127\n");
  command("missing_cmd && echo skip >never; echo $?\n","127\n");
  require(OpenAtV2(directory,"never",FS_READ)==S_NOTFOUND,"no skipped creation");
  command("echo ok || missing_cmd <bad >never\n","ok\n");
  require(streq(shell_output,"ok\n"),"no skipped diagnostics");
  command("echo ok || cat missing - another >never\n","ok\n");
  require(streq(shell_output,"ok\n") && OpenAtV2(directory,"never",FS_READ)==S_NOTFOUND,"skipped inputs");
  command("echo before >untouched; echo bad &&\n","syntax error");
  require(OpenAtV2(directory,"untouched",FS_READ)==S_NOTFOUND,"whole line before effects");
  command("echo ok || echo 'bad\n","syntax error");
  require(!includes(shell_output,"ok\n"),"skipped syntax still checked");
  command("export MSG=hello; echo \"$MSG\"; unset MSG; echo a\"$MSG\"b\n","hello\nab\n");
  command("mkdir work && cd work && echo abc >in; cat in\n","abc\n");
  command("pwd; cd ..; cat work/in\n","/home/user/work\nabc\n");
  command("ps >f && grep PID f\n","PID PPID");
  command("echo abc | grep z; echo $?\n","1\n");
  command("echo ok; echo \"$?\" '$?' \\$\\?\n","0 $? $?\n");
  command("missing_cmd; echo $? | grep $? && echo found\n","127\nfound\n");
  command("cat <missing || echo $?\n","\n1\n");
  command("export PATH=/missing; hello-fixture || echo $?; export PATH=/boot:/apps\n","127\n");
  command("clear; >blocked; echo unexpected\n",nullptr);
  require(streq(shell_output,"canceled\n") && OpenAtV2(directory,"blocked",FS_READ)==S_NOTFOUND,"interrupt prevented side effects");
  command("status\n","status code=130 reason=3");
  command("find logs -type f -name '*.txt' | wc -l\n","5\n");
  command("ls -R logs\n","logs/sub:\n");
  require(includes(shell_output,"a1.txt") && !includes(shell_output,".hidden.txt"),"recursive listing");
  command("grep -rin OK logs\n","/home/user/logs/sub/a1.txt:1:ok\n");
  require(includes(shell_output,".hidden.txt:1:ok"),"recursive hidden grep");
  command("grep -r missing logs || echo $?\n","1\n");
  command("grep -r ok logs absent 2>issues || echo $?\n","2\n");
  command("du -b logs/sub/a1.txt\n","3\tlogs/sub/a1.txt\n");
  command("du logs\n","\tlogs/sub\n");
  require(includes(shell_output,"\tlogs\n"),"directory totals");
  command("find logs -type d -maxdepth 0\n","logs\n");
  require(streq(shell_output,"logs\n"),"prune at start");
  command("find logs/sub/a1.txt\n","logs/sub/a1.txt\n");
  command("find wide -type f | wc -l\n","530\n");
  command("echo wide/* | wc -w\n","530\n");
  command("find ~/logs -type f -name 'a?.txt' | wc -l\n","2\n");
  command("echo before >untouched; echo bad >untouched | cat >logs/*.txt\n","ambiguous redirect");
  contents("untouched","before\n");
  command("echo logs/*/a?.txt >logs/c.txt; rm logs/c.txt\n",nullptr);
  command("echo 'logs/*.txt' logs/*.txt\n","logs/*.txt logs/a b.txt logs/b.txt\n");
  command("ls logs/*.txt\n","logs/a b.txt\nlogs/b.txt\n");
  command("export MASK='logs/*'; echo $MASK logs/\\*.txt logs/none*\n","logs/* logs/*.txt logs/none*\n");
  command("export BASE=logs; echo \"$BASE\"/*/a?.txt\n","logs/sub/a1.txt logs/sub/a2.txt\n");
  command("cat logs/*/x?y\n","ok\n");
  command("echo ok || echo missing/* >never\n","ok\n");
  command("echo intact >first; echo x >first | cat >logs/*.txt\n","ambiguous redirect");
  contents("first","intact\n");
  command("echo x >first >logs/no-match*\n","ambiguous redirect");
  contents("first","intact\n");
  command("echo unique >logs/b.*; cat <logs/b.*\n","unique\n");
  command("cd operands && del *\n","file error",false,true);
  command("cat tree/sentinel; ls -a; cd ..\n","ok\n");
  require(!includes(shell_output,"-r\n") && !includes(shell_output,"--\n"),"generated options are operands");
  Log("CHAIN LISTS PASS\n");

  command("pwd >here; cat here; pwd\n","/home/user\n/home/user\n");
  require(streq(shell_output,"/home/user\n/home/user\n"),"only cat and final pwd print");
  contents("here","/home/user\n");
  command("missing_cmd 2>err; status >saved && echo $?\n","127\n");
  command("cat saved\n","status code=127 ");
  command("help unknown >quiet 2>diagnostic || echo $?\n","1\n");
  contents("quiet",""); contents("diagnostic","help: unavailable command\n");
  command("pwd bad >quiet 2>&1\n",nullptr);
  contents("quiet","usage error\n");
  command("help pwd >info; grep workspace info\n","workspace directory");
  command("export VALUE=passed; env >vars; grep VALUE vars\n","VALUE=passed\n");
  command("history >past; grep 'history >past' past\n","history >past");
  command("pwd >/boot/forbidden || echo $?; pwd\n","1\n/home/user\n");
  command("pwd >reject <src\n","output redirection only");
  command("cd / >reject\n","builtin redirection unavailable");
  command("pwd >reject &\n","builtins cannot run");
  command("help pwd | grep workspace\n","workspace directory");
  command("echo history-marker\n","history-marker");
  command("history | grep history-marker | wc -l\n","2\n");
  command("pwd | cat <src\n","key x\n");
  command("export HUGE=0123456789abcdef\n",nullptr);
  for (int i=0;i<12;i++) command("export HUGE=$HUGE$HUGE\n",nullptr);
  command("env | cat || echo $?\n","builtin pipeline: would block");
  command("echo $HUGE | cat >untouched\n","argument limit");
  contents("untouched","before\n");
  command("unset HUGE; pwd | wc -l\n","1\n");
  command("pwd | help >reject\n","builtins cannot run");
  command("cat <absent\n","error -4 (not found)");
  command("help kill\n","kill PID");
  const char* invalidKills[]={"kill\n","kill ''\n","kill 0\n","kill +1\n","kill -1\n",
        "kill %1\n","kill 1x\n","kill -9 1\n","kill 1 2\n","kill 4294967296\n","kill 18446744073709551617\n"};
  for (const char* invalid : invalidKills) {
    command(invalid,nullptr);
    command("echo $?\n","2\n");
  }
  command("kill 4294967295 && echo wrong || echo $?\n","process not found\n1\n");
  command("kill 1 >reject || echo $?\n","builtin redirection unavailable\n2\n");
  command("kill 1 &\n","builtins cannot run");
  command("echo x >reject | kill 1\n","builtins cannot run");
  command("kill 1 | cat >reject\n","builtins cannot run");
  require(OpenAtV2(directory,"reject",FS_READ)==S_NOTFOUND,"refused before creating target");
  command("echo hello >input; cat <input | grep hello | wc >counts && cat counts\n","1 1 6\n");
  contents("counts","1 1 6\n");
  command("cat missing 2>errors || cat errors\n","cat: file error -4",false,true);
  command("cat <input | grep absent || echo $?\n","1\n");
  command("grep -i HELLO input && echo $?\n","hello\n0\n");
  command("grep missing input || echo $?\n","1\n");
  command("grep hello absent input 2>errors || echo $?\n","/home/user/input:hello\n2\n");
  contents("errors","grep: file error -4: /home/user/absent (not found)\n");
  Log("CHAIN BUILTINS PASS\n");

  command("cat <src | grep key 2>err | wc >out\n",nullptr);
  require(!*shell_output,"no pipeline data on terminal");
  contents("out","1 2 6\n"); contents("err","");
  command("cat missing 2>&1 | wc\n","1 7 51\n");
  command("cat missing >all 2>&1 | wc\n","0 0 0\n");
  contents("all","cat: file error -4: /home/user/missing (not found)\n");
  command("cat missing 2>&1 >alone | wc\n","1 7 51\n");
  contents("alone","");
  command("echo unused | cat <src | wc\n","2 3 11\n");
  command("echo value >file | wc\n","0 0 0\n");
  contents("file","value\n");
  command("bad 2>&1 | cat\n","unknown command: bad");
  command("status\n","status code=127 ");
  command("echo -e '\\q' | cat >file\n","unsupported escape");
  contents("file","value\n");
  Log("CHAIN MERGE PASS\n");

  command("cat <src | grep key 2>missing/sub | wc >out\n","redirect: missing/sub");
  contents("out","");
  command("cat <src | grep key | wc\n","1 2 6\n");
  command("export FILL_SLOTS=1\n",nullptr);
  command("cat <src | cat | wc >out\n","start failed -8",false,true);
  command("status\n","start=-8");
  command("unset FILL_SLOTS\n",nullptr);
  command("cat <src | cat | wc >out\n",nullptr);
  contents("out","2 3 11\n");
  PipePair held[PIPE_COUNT]{};
  u32 used=0;
  while (used<PIPE_COUNT && PipeCreate(64,&held[used])==S_OK) { ++used; }
  auto releasePipe=[&]() {
    const auto& p=held[--used];
    require(!Close(p.read) && !Close(p.write),"release pressure pipe");
  };
  require(used>2,"pipe budget");
  releasePipe();
  releasePipe();
  command("cat <src|cat|cat|wc >out\n","start failed -8",false,true);
  while (used) { releasePipe(); }
  command("cat <src|cat|cat|wc >out\n",nullptr);
  contents("out","2 3 11\n");
  Log("CHAIN ROLLBACK PASS\n");

  command("export MEASURE_SLOTS=1\n",nullptr);
  command("export EXIT_TIMEOUT=1\n",nullptr);
  const int remote=TerminalCreate(80,25), extra=TerminalCreate(100,30);
  require(remote>0 && extra>0,"parallel controls");
  // Use the remote Shell entry with a gated stdin so both sessions have
  // a job numbered 1 throughout the measured local pipeline.
  ProcessCreateSpec spec{};
  spec.size=sizeof(spec); spec.version=1; spec.policy=PROCESS_STRICT;
  spec.control=remote; spec.image_directory=spec.directory=StartDirectory();
  spec.directory_rights=FS_RIGHTS; spec.path=(u32)"boot/pvsh.xqtb";
  const char* argv[]={"remote-once","cat | wc"};
  u32 pid=0;
  const int child=CreateProcessVector(&spec,&pid,2,argv);
  require(child>0,"remote root");
  TerminalInfo view{};
  const u32 begin=StreamTicks();
  do {
    Yield(1);
    require(StreamTicks()-begin<1000 && !TerminalGetInfo(remote,&view),"remote foreground");
  } while (!view.foreground || view.foreground==pid);
  const u32 epoch=view.input_epoch;
  for (int i=0;i<9;++i) command("cat &\n","running cat");
  command("export FILL_JOBS=1\n",nullptr);
  command("cat <src|wc >out\n","job table full",false,true);
  command("unset FILL_JOBS\n",nullptr);
  command("jobs\n","[9] ");
  require(includes(shell_output,"[1] ") && includes(shell_output,"cat &"),"original jobs preserved");
  command("cat <src|cat|cat|cat|cat|cat|cat|cat|wc >out\n","handles peak");
  contents("out","2 3 11\n");
  command("exit\n","repeat exit");
  command("exit\n","job cleanup failed -13");
  command("echo alive\n","alive\n");
  require(!TerminalGetInfo(remote,&view) && view.input_epoch==epoch,"remote still active");
  // Only the real workspace frontend may override all three root streams.
  // ShellBridge owns a control handle, so deliver EOF through this terminal.
  require(!TerminalFeed(remote,TERM_TEXT,"R\n",2,0) &&
          !TerminalFeed(remote,TERM_EOF,nullptr,0,0),"remote EOF");
  ProcessCompletion result{};
  require(!WaitProcess(child,&result,2000) && result.reason==PROCESS_EXITED &&
          !result.code && !Close(child),"remote done");
  char sample[128]{};
  require(TerminalDrain(remote,sample,sizeof(sample)-1)>0 && includes(sample,"1 1 2\n"),
          "isolated remote output");
  require(!Close(remote) && !Close(extra),"parallel cleanup");
  Log("CHAIN SLOTS PASS\n");
}

template<class Command>
static void checkExitCommit(Command& command) {
  command("cat >waiting &\n","running cat");
  command("exit\n","repeat exit");
  command("exit\n","retry to save changes",false,true);
  require(includes(shell_output,"save failed"),"exit commit failure retained");
  command("status\n","status code=1 ");
  Log("CHAIN SAVE PASS\n");
}
