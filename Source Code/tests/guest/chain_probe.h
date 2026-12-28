#pragma once
template<class Command>
static void checkChain(Command& command,int directory) {
  auto contents=[&](const char* name,const char* expected) {
    int file=OpenAtV2(directory,name,FS_READ);
    require(file>0,"chain result exists");
    char data[128]{};
    int n=FileReadAtV2(file,0,data,sizeof(data));
    require(n==(int)strlen(expected) && streq(data,expected),"exact pipeline result");
    Close(file);
  };
  command("cat <src | grep key 2>err | wc >out\n",nullptr);
  require(!*shell_output,"no pipeline data on terminal");
  contents("out","1 2 6\n"); contents("err","");
  command("cat missing 2>&1 | wc\n","1 4 19\n");
  command("cat missing >all 2>&1 | wc\n","0 0 0\n");
  contents("all","cat: file error -4\n");
  command("cat missing 2>&1 >alone | wc\n","1 4 19\n");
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
  command("cat <src | grep key | wc >out\n",nullptr);
  contents("out","1 2 6\n");
  command("export FILL_SLOTS=1\n",nullptr);
  command("cat <src | cat | wc >out\n","start failed -8",false,true);
  command("status\n","start=-8");
  command("unset FILL_SLOTS\n",nullptr);
  command("cat <src | cat | wc >out\n",nullptr);
  contents("out","2 3 11\n");
  Log("CHAIN ROLLBACK PASS\n");

  command("export MEASURE_SLOTS=1\n",nullptr);
  command("export EXIT_TIMEOUT=1\n",nullptr);
  for (int i=0;i<7;++i) command("cat &\n","running cat");
  command("cat <src|cat|cat|cat|cat|cat|cat|wc >out\n","handles peak");
  contents("out","2 3 11\n");
  command("exit\n","repeat exit");
  command("exit\n","job cleanup failed -13");
  command("echo alive\n","alive\n");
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
