#pragma once
// Keep the observed object open while gcmd looks up the same path. A new
// live node can receive a new change token even if its contents are unchanged.
template<class Command>
static void checkShellStat(Command& command,int directory) {
  auto check=[&](int handle,const char* cmd,const char* prefix) {
    FileStatV2 st{};
    require(handle>0 && FileGetStatV2(handle,&st)==S_OK,"stat oracle");
    command(cmd,prefix);
    const char* p=shell_output;
    auto literal=[&](const char* expected) {
      while (*expected) require(*p++==*expected++,"stat field label");
    };
    auto field=[&](const char* key,u64 value) {
      literal(key);
      require(*p>='0' && *p<='9',"stat decimal");
      u64 actual=0;
      while (*p>='0' && *p<='9') actual=actual*10+(*p++-'0');
      require(actual==value,"stat value differs from FileStatV2");
    };
    literal(prefix);
    literal(st.kind==FILE_DIRECTORY ? ": type=directory" : ": type=file");
    field(" length=",st.length);
    field(" allocated_bytes=",st.allocated_bytes);
    field(" mount_id=",st.mount_id);
    field(" object_key=",st.object_key);
    field(" change=",st.change);
    field(" readonly=",st.readonly);
    require(streq(p,"\n"),"stat single record");
    return st;
  };
  command("help stat\n","stat [--] path [path ...]");
  command("stat\n","usage: stat");
  command("status\n","status code=2 ");
  command("stat -\n","usage: stat");
  command("stat -- -b\n","/home/user/-b: type=file length=2 ");
  command("stat /boot/readme.txt\n","/boot/readme.txt: type=file ");
  require(includes(shell_output," readonly=1\n"),"stat read-only system mount");
  auto dir=check(directory,"stat /home/user\n","/home/user");
  require(dir.kind==FILE_DIRECTORY && !dir.readonly,"stat data directory");

  int old=OpenAtV2(directory,"empty",FS_READ);
  auto before=check(old,"stat empty\n","/home/user/empty");
  require(!before.length && !before.allocated_bytes,"stat empty");
  command("echo one >>empty\n",nullptr);
  auto after=check(old,"stat empty\n","/home/user/empty");
  require(after.length==4 && before.mount_id==after.mount_id && before.object_key==after.object_key &&
          before.change!=after.change,"append keeps identity");
  int appendFile=OpenAtV2(directory,"empty",FS_WRITE);
  int appender=FileStream(appendFile,STREAM_MODE_APPEND);
  require(appendFile>0 && appender>0,"open prior append stream");
  Close(appendFile);
  command("echo two >empty\n",nullptr);
  int replaced=OpenAtV2(directory,"empty",FS_READ);
  auto fresh=check(replaced,"stat empty\n","/home/user/empty");
  require(fresh.length==4 && fresh.mount_id==after.mount_id && fresh.object_key==after.object_key,
          "echo truncates the existing inode");
  require(StreamWriteAll(appender,"later\n",6)==S_OK,"prior append after truncation");
  Close(appender);
  expectShellFile(directory,"empty","two\nlater\n");
  Close(replaced); Close(old);
  command(">empty\n",nullptr);

  int sparse=OpenAtV2(directory,"sparse",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  require(sparse>0 && FileWriteAtV2(sparse,0x100000003ull,"x",1)==1,"stat sparse fixture");
  auto wide=check(sparse,"stat sparse\n","/home/user/sparse");
  require(wide.length==0x100000004ull && wide.allocated_bytes && wide.allocated_bytes<wide.length,
          "stat sparse allocation");
  Close(sparse);
  command("stat empty absent sparse >mix 2>errors\n",nullptr);
  command("status\n","status code=1 ");
  expectShellFile(directory,"errors","stat: file error -4: /home/user/absent (not found)\n");
  command("cat mix\n","/home/user/empty: type=file length=0 ");
  require(includes(shell_output,"\n/home/user/sparse: type=file length=4294967300 "),"stat continues after error");
  command("rm sparse\n",nullptr);
  Log("REDIRECT STAT PASS\n");
}

template<class Command>
static void checkRedirects(Command& command,int directory) {
  auto contents=[&](const char* name,const char* expected) { expectShellFile(directory,name,expected); };
  command(">empty\n",nullptr);
  command("status\n","status code=0 ");
  contents("empty","");
  command("1>~/first echo alpha 2>errors beta\n",nullptr);
  contents("first","alpha beta\n");
  command("cat 0<first 1>copy\n",nullptr);
  command("echo more 1>>copy\n",nullptr);
  contents("copy","alpha beta\nmore\n");
  command("export MSG='a | b=x'\n",nullptr);
  command("hello-fixture.xqtb check-env >env-out \"$MSG\"\n",nullptr);
  contents("env-out","env received\n");
  command("/boot/hello-fixture.xqtb one two >explicit\n",nullptr);
  contents("explicit","hello one two\n");
  command("cat absent >all 2>&1\n",nullptr);
  require(!*shell_output,"merged diagnostic not on terminal");
  contents("all","cat: file error -4: /home/user/absent (not found)\n");
  command("cat absent 2>&1 >alone\n","cat: file error -4",false,true);
  contents("alone","");
  command("missing_cmd 2>err\n",nullptr);
  command("status\n","status code=127 ");
  command("missing_cmd 2>>err\n",nullptr);
  contents("err","unknown command: missing_cmd\nunknown command: missing_cmd\n");
  command("cp /boot/hello-fixture.xqtb prog\n",nullptr);
  command("~/prog >~/out 2>denied\n",nullptr);
  command("status\n","status code=126 ");
  command("cat denied\n","execution denied");
  command("echo A >'a b'; echo B >-b; echo C >-\n",nullptr);
  command("cat -- 'a b' - - -b ./- <./- >mix\n",nullptr);
  contents("mix","A\nC\nB\nC\n");
  command("cat -- -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b -b | wc\n","25 25 50\n");
  command("grep -- B absent -b >mix 2>errors\n",nullptr);
  command("status\n","status code=2 ");
  contents("mix","/home/user/-b:B\n");
  contents("errors","grep: file error -4: /home/user/absent (not found)\n");
  command("wc 'a b' - <./- >mix\n",nullptr);
  contents("mix","1 1 2 /home/user/a b\n1 1 2 -\n2 2 4 total\n");
  command("cat 'a b' absent ./- >mix 2>&1\n",nullptr);
  contents("mix","A\ncat: file error -4: /home/user/absent (not found)\nC\n");
  Log("REDIRECT BIND PASS\n");

  command("cat -n part1 empty part2 blanks no-lf >mix\n",nullptr);
  contents("mix","1\tabcd\n2\t\n3\t\n4\ta\n5\tb");
  command("grep -c ab part1 absent part2 >mix 2>errors\n",nullptr);
  command("status\n","status code=2 ");
  contents("mix","/home/user/part1:1\n/home/user/part2:0\n");
  contents("errors","grep: file error -4: /home/user/absent (not found)\n");
  command("grep -in B no-lf lf >mix\n",nullptr);
  contents("mix","/home/user/no-lf:2:b\n/home/user/lf:2:b\n");
  command("grep -ivnc A lf >mix\n",nullptr);
  contents("mix","1\n");
  command("grep -v -c '' blanks >mix\n",nullptr);
  command("status\n","status code=1 ");
  contents("mix","0\n");
  command("grep -n '' blanks >mix\n",nullptr);
  contents("mix","1:\n2:\n");
  command("wc -l part1 absent part2 >mix 2>errors\n",nullptr);
  command("status\n","status code=1 ");
  contents("mix","0 /home/user/part1\n1 /home/user/part2\n1 total\n");
  contents("errors","wc: file error -4: /home/user/absent (not found)\n");
  command("wc -cw -l boundary\n","1 2 65545\n");
  command("cat -n boundary | wc -c\n","65549\n");
  command("grep -i xab boundary | wc\n","1 1 65541\n");
  command("grep -ic cd boundary\n","1\n");
  command("grep -ivn cd boundary >mix\n",nullptr);
  contents("mix","2:last");
  Log("REDIRECT FILTERS PASS\n");
  checkShellStat(command,directory);

  command("uniq -c groups >mix\n",nullptr);
  contents("mix","1 b\n1 a\n1 b\n");
  command("sort groups | uniq -c >mix\n",nullptr);
  contents("mix","1 a\n2 b\n");
  command("sort -r <prefix >mix\n",nullptr);
  contents("mix","ab\nab\na\nA\n\n");
  command("uniq no-lf >mix\n",nullptr);
  contents("mix","a\nb");
  command("sort empty | uniq -c >mix\n",nullptr);
  contents("mix","");
  command("uniq -c blanks >mix\n",nullptr);
  contents("mix","2 \n");
  auto binary=[&](const char* cmd,const char* expected,u32 size) {
    command(cmd,nullptr);
    int fd=OpenAtV2(directory,"mix",FS_READ);
    char bytes[32];
    require(fd>0 && FileReadAtV2(fd,0,bytes,sizeof(bytes))==(int)size,"binary length");
    Close(fd);
    for (u32 i=0;i<size;++i) require(bytes[i]==expected[i],"binary ordering");
  };
  binary("uniq raw >mix\n","\xff\na\r\na\0\na\n",10);
  binary("sort raw >mix\n","a\na\na\0\na\r\n\xff\n",12);
  command("uniq -c repeated | wc -c\n","65544\n");
  command("sort repeated | head -n 1 >mix\n",nullptr);
  command("status\n","status code=0 ");
  contents("mix","q\n");
  command("sort many-lf >mix\n","8 MiB budget");
  command("status\n","status code=1 ");
  contents("mix","");
  command("sort padding >mix\n","8 MiB budget");
  contents("mix","");
  command("uniq padding >mix\n","4 MiB");
  command("status\n","status code=1 ");
  Log("REDIRECT GROUPING PASS\n");

  command("tee\n","usage: tee");
  command("status\n","status code=2 ");
  command("tee copy <raw >mix\n",nullptr);
  command("status\n","status code=0 ");
  auto rawCopy=[&](const char* name) {
    const u8 expected[]={255,10,97,13,10,97,0,10,97,10,97};
    u8 data[16];
    int fd=OpenAtV2(directory,name,FS_READ);
    require(fd>0 && FileReadAtV2(fd,0,data,sizeof(data))==sizeof(expected),"tee binary length");
    Close(fd);
    for (u32 i=0;i<sizeof(expected);++i) require(data[i]==expected[i],"tee binary contents");
  };
  rawCopy("copy"); rawCopy("mix");
  command("tee /boot/readme.txt <groups >mix\n","tee: open error");
  command("status\n","status code=1 ");
  contents("mix","b\na\nb\n");
  command("tee ./groups <groups\n","same file");
  command("tee -a groups <groups\n","same file");
  command("tee groups <rows >>groups\n","same file");
  command("tee unused <groups >>groups\n","same file");
  require(OpenAtV2(directory,"unused",FS_READ)==S_NOTFOUND,"feedback before creation");
  contents("groups","b\na\nb\n");
  command("tee copy <repeated | head -n 1 | wc -c\n","65538\n");
  command("status\n","status code=0 ");
  command("wc -c copy\n","131078\n");
  command("export PAVONIS_TEST_TEE_SHORT=1\n",nullptr);
  command("tee -a mix <chunk | wc -c\n","4096\n");
  command("unset PAVONIS_TEST_TEE_SHORT\n",nullptr);
  int resumed=OpenAtV2(directory,"mix",FS_READ);
  static char suffix[4097];
  require(resumed>0 && FileReadAtV2(resumed,6,suffix,sizeof(suffix))==4096,"tee resumed length");
  Close(resumed);
  for (int i=0;i<4096;++i) require(suffix[i]==(i<1024?'T':'U'),"tee resumed exact suffix");
  command("tee copy <empty >mix\n",nullptr);
  contents("copy","");
  command("echo old >race\n",nullptr);
  command("tee race >signal\n","tee: publish error -11");
  command("status\n","status code=1 ");
  contents("race","Nld\n");
  command("tee race >cancel-signal\n",nullptr,true);
  contents("race","Nld\n");
  command("tee race <groups >mix\n",nullptr);
  contents("race","b\na\nb\n");
  Log("REDIRECT TEE PASS\n");

  command("cat <absent >first\n","redirect: absent");
  contents("first","alpha beta\n");
  command("cat >first <absent\n","redirect: absent");
  contents("first","");
  command("echo no >first >/boot/forbidden\n","redirect: /boot/forbidden");
  command("status\n","status code=1 ");
  command("echo old >keep\n",nullptr);
  command("echo -e '\\q' >>never\n","unsupported escape");
  command("echo -e '\\q' >keep\n","unsupported escape");
  command("cat >keep <''\n","redirect:");
  command("cat >keep <\n","syntax error at byte");
  contents("keep","old\n");
  require(OpenAtV2(directory,"never",FS_READ)==S_NOTFOUND,"invalid append has no side effect");
  command("echo ok >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b >a >b\n",nullptr);
  contents("b","ok\n");
  Log("REDIRECT ORDER PASS\n");

  command("head -n 0; tail -n 0; echo zero\n","zero\n");
  command("head -n 0 absent\n","file error",false,true);
  command("status\n","status code=1 ");
  command("tail -n 4294967296 rows >never\n","usage: tail");
  command("status\n","status code=2 ");
  require(OpenAtV2(directory,"never",FS_READ)==S_NOTFOUND,"invalid count before redirects");
  command("head empty >mix; tail <empty >>mix\n",nullptr);
  contents("mix","");
  command("head rows | wc; tail rows | wc\n","10 10 20\n10 10 20\n");
  command("head -n 1 no-lf >mix; head -n 1 <no-lf >>mix; cat no-lf | head -n 1 >>mix\n",nullptr);
  contents("mix","a\na\na\n");
  command("tail -n 1 no-lf >mix; tail -n 1 <no-lf >>mix; cat no-lf | tail -n 1 >>mix\n",nullptr);
  contents("mix","bbb");
  command("tail -n 1 lf >mix; tail -n 1 <lf >>mix; cat lf | tail -n 1 >>mix\n",nullptr);
  contents("mix","b\nb\nb\n");
  command("tail -n 1 blanks >mix; tail -n 1 <blanks >>mix; head -n 1 blanks | tail >>mix\n",nullptr);
  contents("mix","\n\n\n");
  command("head -n 99 no-lf >mix; tail -n 99 no-lf >>mix; cat no-lf | tail -n 4294967295 >>mix\n",nullptr);
  contents("mix","a\nba\nba\nb");
  command("cat padding | head -n 1 >mix\n",nullptr);
  command("status\n","status code=0 ");
  contents("mix","p\n");
  command("head -n 3 padding | tail -n 2 | wc\n","2 1 65535\n");
  command("head -n 3 padding | wc\n","3 2 65537\n");
  command("tail -n 1 keep >>keep\n","same file");
  contents("keep","old\n");
  command("export PAVONIS_TEST_LINES=1\n",nullptr);
  command("tail -n 1 padding >mix\n",nullptr);
  contents("mix","z\n");
  command("tail -n 1 <padding >mix\n","4 MiB queue budget");
  command("status\n","status code=1 ");
  contents("mix","");
  command("unset PAVONIS_TEST_LINES\n",nullptr);
  Log("REDIRECT LINES PASS\n");

  command("cat <keep >>keep\n","same file");
  command("grep old ./keep >>keep\n","same file");
  command("status\n","status code=2 ");
  contents("keep","old\n");
  command("wc <keep >>keep\n",nullptr);
  contents("keep","old\n1 1 4\n");
  command("cat 'a b' ./keep ./- >>keep\n","same file");
  command("status\n","status code=1 ");
  contents("keep","old\n1 1 4\nA\nC\n");
  command("cat <keep >keep\n",nullptr);
  contents("keep","");

  command("export PAVONIS_TEST_COUNT=1\n",nullptr);
  for (int pass=0;pass<2;++pass) {
    command(pass?"unset PAVONIS_TEST_DIRECT\n":"export PAVONIS_TEST_DIRECT=1\n",nullptr);
    const char* runs[]={"ps >bench\n","wc rows >bench\n","grep x rows >bench\n","cat rows >bench\n"};
    for (u32 i=0;i<4;++i) {
      command(runs[i],nullptr);
      command("status\n","status code=0 ");
      if (!i) command("grep PID bench\n","PID PPID");
      else if (i==1) contents("bench","32 32 64\n");
      else contents("bench","x\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\nx\n");
    }
  }
  Log("REDIRECT FEEDBACK PASS\n");
}

template<class Command>
static void checkRedirectFailure(Command& command,int directory) {
  int file=OpenAtV2(directory,"filler",FS_WRITE,OPEN_CREATE);
  require(file>0,"space fixture");
  u32 at=0,chunk=FILE_V2_IO_MAX;
  for (;;) {
    int n=FileWriteAtV2(file,at,shell_output,chunk);
    if (n==S_NOSPC && chunk>1024) { chunk=1024; continue; }
    if (n==S_NOSPC) break;
    require(n>0 && at<16*1024*1024,"fill private volume");
    at+=n;
  }
  Close(file);
  // A large file may also need an indirect block. Exhaust individual
  // direct blocks on a fresh inode before testing the worker's final flush.
  int tail=OpenAtV2(directory,"tail-fill",FS_WRITE,OPEN_CREATE);
  require(tail>0,"tail fixture");
  for (u32 i=0;;++i) {
    int n=FileWriteAtV2(tail,i*1024,shell_output,1024);
    if (n==S_NOSPC) break;
    require(n==1024 && i<11,"remaining direct blocks");
  }
  Close(tail);
  command("tee race <lf\n","tee: write error -14");
  require(includes(shell_output,"a\nb\n"),"tee forwards after disk full");
  command("status\n","status code=1 ");
  expectShellFile(directory,"race","b\na\nb\n");
  require(RemoveAt(directory,"reserve",false)==S_OK,"free exactly one direct block");
  command("export PAVONIS_TEST_TEE_SHORT=1\n",nullptr);
  command("tee -a short <chunk | wc -c\n","4096\n");
  require(includes(shell_output,"tee: write error -14"),"tee append runs out of space");
  command("status\n","status code=0 ");
  int prefix=OpenAtV2(directory,"short",FS_READ);
  char bytes[1025];
  require(prefix>0 && FileReadAtV2(prefix,0,bytes,sizeof(bytes))==1024,"append accepted one block");
  Close(prefix);
  for (int i=0;i<1024;++i) require(bytes[i]=='T',"append prefix bytes");
  command("wc rows >empty\n","wc: output error -14",false,true);
  command("status\n","status code=1 ");
  command("grep -c absent rows >empty\n","grep: output error -14",false,true);
  command("status\n","status code=2 ");
  command("missing_cmd; status >empty || echo $?\n","\n1\n",false,true);
  int empty=OpenAtV2(directory,"empty",FS_READ);
  FileStatV2 st{};
  require(empty>0 && !FileGetStatV2(empty,&st) && !st.length,"failed flush left no data");
  Close(empty);
  require(RemoveAt(directory,"filler",false)==0,"release space");
  Log("REDIRECT FLUSH READY\n");
  command("ps >empty\n","save failed",false,true);
  require(includes(shell_output,"command status 0"),"successful worker distinguished from save");
  command("status\n","status code=1 ");
  Log("REDIRECT FAILURE PASS\n");
}
