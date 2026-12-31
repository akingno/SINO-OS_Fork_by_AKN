#ifndef EXT2_STARTUP_SHELL_TEST_H
#define EXT2_STARTUP_SHELL_TEST_H
// Runs the real pvsh and gcmd through their normal foreground session protocol.
static char shell_output[98304];
static bool includes(const char* text,const char* part) {for(;*text;++text){u32 i=0;while(part[i]&&part[i]==text[i]){++i;}if(!part[i]){return true;}}return false;}
static void expectShellFile(int directory,const char* name,const char* expected) {
  int file=OpenAtV2(directory,name,FS_READ);
  require(file>0,"read redirected file");
  char data[257]{};
  int n=FileReadAtV2(file,0,data,sizeof(data)-1);
  require(n==(int)strlen(expected) && streq(data,expected),"exact redirected bytes");
  Close(file);
}
#include "redirect_probe.h"
#include "chain_probe.h"
template<class Command>
static void checkSystemCommands(Command& command,int directory) {
  const char* p=shell_output;
  auto literal=[&](const char* expected) {
    while (*expected) require(*p++==*expected++,"system command field label");
  };
  auto decimal=[&](u32 width=0) {
    u64 value=0;
    const char* first=p;
    while (*p>='0' && *p<='9') {
      require(p-first<10,"system command field too long");
      value=10*value+(*p++-'0');
    }
    require(p!=first && (!width || (u32)(p-first)==width),"system command decimal width");
    return value;
  };
  auto uptime=[&](bool redirect) {
    SystemSnapshot start{},end{};
    require(QuerySystemSnapshot(&start)==S_OK,"before uptime");
    command(redirect?"uptime >up-out\n":"uptime\n",nullptr);
    require(QuerySystemSnapshot(&end)==S_OK,"after uptime");
    if (redirect) command("cat up-out\n",nullptr);
    p=shell_output;
    literal("up "); u64 days=decimal();
    literal("d "); u64 hours=decimal(2);
    literal(":"); u64 minutes=decimal(2);
    literal(":"); u64 seconds=decimal(2);
    require(streq(p,"\n") && hours<24 && minutes<60 && seconds<60,"uptime layout");
    u64 total=((days*24+hours)*60+minutes)*60+seconds;
    require(start.ticks_hz && start.ticks_hz==end.ticks_hz &&
            start.ticks<(total+1)*start.ticks_hz && total*end.ticks_hz<=end.ticks,
            "uptime within measured tick interval");
    return total;
  };
  command("help aliases\n","aliases.conf");
  command("aliases | grep cls\n","cls=clear");
  command("help md\n","mkdir");
  command("help uptime\n","HH:MM:SS");
  command("help free\n","KiB");
  const u64 first=uptime(false);
  require(uptime(true)>=first,"uptime nondecreasing");
  command("free >mem-out\n",nullptr);
  command("cat mem-out\n",nullptr);
  p=shell_output;
  literal("KiB total="); u64 total=decimal();
  literal(" used="); u64 used=decimal();
  literal(" free="); u64 idle=decimal();
  SystemSnapshot s{};
  require(QuerySystemSnapshot(&s)==S_OK && streq(p,"\n") && total && used+idle==total &&
          total*1024==((u64)s.low_published+s.high_published)*s.page_bytes,"managed KiB conserved");
  command("free extra >mem-out 2>up-out\n",nullptr);
  command("status\n","status code=2 ");
  expectShellFile(directory,"mem-out","");
  expectShellFile(directory,"up-out","usage: free\n");
  command("uptime extra\n","usage: uptime");
  command("status\n","status code=2 ");
  command("rm up-out mem-out\n",nullptr);
}
static int ext2_mount_check(bool fallback){
  int root=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);require(root>0,"workspace always available");
  FileStatV2 stat{};require(FileGetStatV2(root,&stat)==0&&!!stat.readonly==fallback,"workspace readonly state");
  int h=OpenAtV2(root,"matrix-created",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  if(fallback){require(h==S_READONLY,"fallback denies mutation");}
  else{require(h>0&&FileWriteAtV2(h,0,"matrix",6)==6,"mounted workspace writable");Close(h);require(RemoveAt(root,"matrix-created",0)==0,"matrix cleanup");CommitInfoV2 result{};require(DirectoryCommitV2(root,&result)==0&&result.durable,"matrix durable");}
  Close(root);Log("EXT2 MATRIX PASS\n");return 0;
}
static int ext2_wide_io() {
  int root=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);
  require(root>0,"wide root grant");
  int file=OpenAtV2(root,"wide",FS_READ|FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);
  require(file>0,"wide create");
  const u64 at=0x100000003ull;char output[5]{};
  require(FileWriteAtV2(file,at,"wide",4)==4&&FileReadAtV2(file,at,output,4)==4&&streq(output,"wide"),"wide offset roundtrip");
  FileStatV2 st{};require(FileGetStatV2(file,&st)==0&&st.length==at+4,"wide stat length");
  FileIoV2 invalid{sizeof(invalid),FILE_V2_VERSION,~0ull-1,0,4,0,0};
  require(api(SYS_FILE_READ_AT,file,(u32)&invalid,sizeof(invalid))==S_FILETOOLARGE,"wide overflow rejected");
  require(FileAppendV2(file,"A",1)==1&&Close(file)==0,"wide append and release");
  CommitInfoV2 saved{};require(DirectoryCommitV2(root,&saved)==0&&saved.durable&&saved.commit_sequence,"wide commit");
  Close(root);Log("EXT2 CANDIDATE WIDE PASS\n");return 0;
}
static int ext2_interrupted(bool recovered){
  int d=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);require(d>0,"recovery workspace");
  int h=OpenAtV2(d,"kept",FS_READ);char bytes[23]{};require(h>0&&FileReadAtV2(h,0,bytes,22)==22&&streq(bytes,"committed bytes remain"),"committed bytes survive interruption");Close(h);
  if(recovered){Close(d);Log("EXT2 RECOVERED PASS\n");return 0;}
  h=OpenAtV2(d,"dirty-work",FS_WRITE);require(h>0&&FileWriteAtV2(h,0,"X",1)==1,"uncommitted write");Log("EXT2 INTERRUPT READY\n");for(;;){Yield(1);require(FileWriteAtV2(h,0,"X",1)==1,"ongoing interrupted write");}
}
static int ext2_loader_change(){
  int d=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);require(d>0,"loader mutation authority");int file=OpenAtV2(d,"changing.xqtb",FS_WRITE);require(file>0,"loader mutation handle");
  Log("EXT2 LOADER CHANGE READY\n");Yield(20);require(FileWriteAtV2(file,8u*1024*1024-1,"M",1)==1,"mutate loading image");Close(file);Close(d);Log("EXT2 LOADER CHANGE PASS\n");return 0;
}
template<class Command>
static void checkShellEnvironment(Command& command,int directory) {
  command("echo a b c d e f g h i j k l m n o p q r\n","a b c d e f g h i j k l m n o p q r\n");
  command("export MSG='a | b=x'\n",nullptr);
  command("env\n","MSG=a | b=x\n");
  command("cp /boot/hello-fixture.xqtb hello-fixture.xqtb\n",nullptr);
  command("export PATH=/home/user\n",nullptr);
  command("hello-fixture.xqtb check-env \"$MSG\"\n","execution denied");
  command("rm hello-fixture.xqtb\n",nullptr);
  command("export PATH=:/boot/missing::/boot\n",nullptr);
  command("hello-fixture.xqtb check-env \"$MSG\"\n","env received\n");
  command("echo '$MSG' \\$MSG ${MSG}\n","$MSG $MSG a | b=x\n");
  command("unset MSG\n",nullptr);
  command("echo A \"$MSG\" B\n","A  B\n");
  command("export X=1234567890\n",nullptr);
  for(int i=0;i<4;++i) command("export X=$X$X$X$X$X$X$X$X\n",nullptr);
  command("echo $X$X$X$X > overflow\n","argument limit");
  require(OpenAtV2(directory,"overflow",FS_READ)==S_NOTFOUND,"over-budget command has no side effects");
  command("unset X\n",nullptr);
  command("export PATH=/boot:/apps\n",nullptr);
}

template<class Command>
static void checkPathCommands(Command& command,int directory) {
  auto exists=[&](const char* path,bool dir) {
    int fd=OpenAtV2(directory,path,dir?FS_LOOKUP:FS_READ,dir?OPEN_DIRECTORY:0);
    require(fd>0,"multi-path entry missing");
    Close(fd);
  };
  auto absent=[&](const char* path) {
    require(OpenAtV2(directory,path,FS_READ)==S_NOTFOUND,"unexpected multi-path entry");
  };
  command("mkdir -p\n","usage: mkdir");
  command("status\n","status code=2 ");
  command("mkdir -\tbatch/left/deep batch/right\n",nullptr);
  command("md -p batch/left/deep batch/right/./ batch/new/../other\n",nullptr);
  command("status\n","status code=0 ");
  exists("batch/left/deep",true); exists("batch/new",true); exists("batch/other",true);
  command("echo keep >batch/file\n",nullptr);
  command("mkdir -p batch/a batch/file/b batch/c 2>errors\n",nullptr);
  command("status\n","status code=1 ");
  expectShellFile(directory,"errors","mkdir: file error -18: batch/file/b (not a directory)\n");
  exists("batch/a",true); exists("batch/c",true);
  command("mkdir -p batch/file/../escaped /../escape /boot/blocked ~/batch/end\n","batch/file/../escaped",false,true);
  require(includes(shell_output,"/../escape (permission denied)\n") && includes(shell_output,"/boot/blocked (read-only filesystem)\n"),"grant and readonly diagnostics");
  absent("batch/escaped"); exists("batch/end",true);
  command("mkdir batch/one batch/one batch/two 2>errors\n",nullptr);
  expectShellFile(directory,"errors","mkdir: file error -10: batch/one (already exists)\n");
  exists("batch/one",true); exists("batch/two",true);
  command("cd batch\n",nullptr);
  command("touch first file 'space name' left last\n","touch: file error -19: left",false,true);
  command("status\n","status code=1 ");
  expectShellFile(directory,"batch/file","keep\n");
  exists("batch/first",false); exists("batch/space name",false); exists("batch/last",false);
  command("touch -- -p -r\n",nullptr);
  command("rm -R left\n","usage: rm");
  command("cp -r -- left left/deep/blocked || echo blocked\n","blocked\n",false,true);
  absent("batch/left/deep/blocked");
  command("touch left/deep/empty; echo payload >left/data\n",nullptr);
  command("copy -r -- left archive && cat archive/data\n","payload\n");
  exists("batch/archive/deep/empty",false);
  command("cp -r left archive && cat archive/left/data\n","payload\n");
  command("rm -r -- . || echo protected\n","protected\n",false,true);
  command("del -r -- archive && echo removed\n","removed\n");
  absent("batch/archive"); expectShellFile(directory,"batch/left/data","payload\n");
  command("rm left/deep/empty left/data\n",nullptr);
  command("rm -- -p -r\n",nullptr);
  command("mkdir safety; cd safety; mkdir tree; touch -- -r --; rm *\n","file error -19",false,true);
  exists("batch/safety/tree",true);
  command("touch -- -r --; rm -- *\n","file error -19",false,true);
  exists("batch/safety/tree",true);
  command("cd ..; rm -r -- safety\n",nullptr);
  absent("batch/safety");
  command("rm first left missing last 2>../errors\n",nullptr);
  command("status\n","status code=1 ");
  expectShellFile(directory,"errors","rm: file error -19: left (is a directory)\nrm: file error -4: missing (not found)\n");
  absent("batch/first"); absent("batch/last"); exists("batch/left",true);
  command("rmdir one left two\n","rmdir: file error -20: left",false,true);
  absent("batch/one"); absent("batch/two"); exists("batch/left/deep",true);
  command("rmdir left/deep left\n",nullptr);
  command("rm file spa\t\n",nullptr);
  absent("batch/space name");
  static char line[384];
  copy(line,"touch before ");
  u32 n=strlen(line);
  for (u32 i=0;i<256;++i) line[n++]='x';
  copy(line+n," after\n");
  command(line,"touch: file error -21: ",false,true);
  exists("batch/before",false); exists("batch/after",false);
  command("rm before after\n",nullptr);
  command("cd ..\n",nullptr);
  command("rmdir batch/right batch/new batch/other batch/a batch/c batch/end batch\n",nullptr);
  absent("batch");
  command("rm errors\n",nullptr);
}
static int ext2_shell(const char* mode="ext2-shell") {
  bool performance=streq(mode,"ext2-perf"),cold=streq(mode,"ext2-cold")||streq(mode,"ext2-perf-cold");
  int control=TerminalCreate(120,25);
  int directory=GrantDirectory("/home/user",FS_WORKSPACE_RIGHTS);
  int shell=TestSpawnRoot(control,StartDirectory(),FS_RIGHTS,"boot/pvsh.xqtb",
      streq(mode,"chain")?"shell-chain-test":
      (streq(mode,"ext2-commit-failure") || streq(mode,"redirect-failure") || streq(mode,"chain-save"))?"shell-commit-test":"shell-write");
  require(control>0&&directory>0&&shell>0,"ext2 shell startup");
  TerminalInfo initial{};
  require(TerminalGetInfo(control,&initial)==S_OK && initial.foreground,"shell foreground");
  static u8 oldEdit[416];
  require(TerminalCall(TERM_EDIT_VIEW,control,oldEdit,sizeof(oldEdit),0,0)==S_INVALID,"old edit layout rejected");
  bool promptReady=false;
  auto command=[&](const char* text,const char* expected,bool cancel=false,bool failure=false) {
    Log("EXT2 COMMAND ");Log(text);Log("\n");
    u32 begin=StreamTicks(),used=0,sent=0,cancelAt=0;int child=0;bool issued=promptReady,submitted=false,feedReady=promptReady;
    u32 lastWrite=0,writes=0;
    shell_output[0]=0;
    while(StreamTicks()-begin<(performance?540000u:6000u)) {
      char bytes[256];int n; do {n=TerminalDrain(control,bytes,sizeof(bytes));
      require(n>=0||n==S_AGAIN,"ext2 drain");
      if(n>0){require(used+(u32)n<sizeof(shell_output),"ext2 output bound");memcpy(shell_output+used,bytes,(u32)n);used+=(u32)n;shell_output[used]=0;} }while(n>0);
      TerminalEdit edit{};
      int e=TerminalCall(TERM_EDIT_VIEW,control,&edit,sizeof(edit),0,0);
      if(e==S_OK){
        if(edit.action==2 && streq(mode,"chain")) {
          // The Shell is blocked on this ACK between two commands.
          require(!edit.bytes && !edit.cursor,"mid-list clear has no prompt");
          require(TerminalFeed(control,TERM_KEY,nullptr,0,3)==S_OK,"interrupt before next command");
          Log("LIST INTERRUPT QUEUED\n");
        }
        require(TerminalCall(TERM_EDIT_ACK,control,0,0,edit.serial,0)==S_OK,"ext2 edit ack");
        if(edit.action==1&&sent==strlen(text)){submitted=true;}
        if(edit.action==0){
          feedReady=true;
          if(!issued){issued=promptReady=true;used=0;shell_output[0]=0;}
          else if(submitted&&sent==strlen(text)){
            Log(shell_output);
            require(failure||(!includes(shell_output,"file error")&&!includes(shell_output,"save failed")&&!includes(shell_output,"start failed")),"ext2 command success");
            if(cancel){require(cancelAt!=0,"cancel during active copy");char ticks[16];number(StreamTicks()-cancelAt,ticks);Log("EXT2 CANCEL cleanupTicks=");Log(ticks);Log("\n");}
            require(!expected||includes(shell_output,expected),"ext2 command output");return;
          }
        }
      }
      if(issued&&feedReady&&sent<strlen(text)){
        int count=text[sent]==1?TerminalFeed(control,TERM_KEY,nullptr,0,331):TerminalFeed(control,TERM_TEXT,text+sent,1,0);
        require(count>=0||count==S_AGAIN,"ext2 feed");if(count==S_OK){++sent;feedReady=false;}
      }
      TerminalInfo state{};
      require(TerminalGetInfo(control,&state)==S_OK,"inspect command foreground");
      child=state.foreground && state.foreground!=initial.foreground;
      if (child && streq(mode,"edit-commit") && (state.mode&TERM_CAPTURE)) {
        if (!writes && includes(shell_output,"^G Help")) {
          require(!TerminalFeed(control,TERM_TEXT,"x",1,0) &&
                  !TerminalFeed(control,TERM_KEY,nullptr,0,24) &&
                  !TerminalFeed(control,TERM_TEXT,"y",1,0),"edit exit yes");
          writes=1;
        } else if (writes==1 && includes(shell_output,"* Published, disk commit not confirmed")) {
          require(!TerminalFeed(control,TERM_KEY,nullptr,0,24) &&
                  !TerminalFeed(control,TERM_TEXT,"n",1,0),"editor still accepts discard");
          writes=2;
        }
      }
      // Foreground ownership can precede cp's initial stat. Keep changing the
      // source during the copy instead of racing the time spent typing.
      if(child && streq(mode,"ext2-cp-change") && (!writes || StreamTicks()-lastWrite>=10)){
        int file=OpenAtV2(directory,"change-source",FS_WRITE);
        require(file>0 && FileWriteAtV2(file,0,writes%2?"N":"M",1)==1,"mutate active cp source");
        Close(file);
        ++writes;
        lastWrite=StreamTicks();
      }
      // Wait for stdout to prove tee has already opened its conditional Stage.
      if (child && (streq(text,"tee race >signal\n") || streq(text,"tee race >cancel-signal\n"))) {
        if (!writes) {
          require(TerminalFeed(control,TERM_TEXT,"data\n",5,0)==S_OK,"tee input");
          writes=1;
        } else if (writes==1) {
          int signal=OpenAtV2(directory,cancel?"cancel-signal":"signal",FS_READ);
          FileStatV2 observed{};
          require(signal>0 && !FileGetStatV2(signal,&observed),"tee signal");
          Close(signal);
          if (observed.length==5) {
            if (cancel) {
              require(TerminalFeed(control,TERM_CANCEL,nullptr,0,0)==S_OK,"cancel tee");
              cancelAt=StreamTicks();
            } else {
              int other=OpenAtV2(directory,"race",FS_WRITE);
              require(other>0 && FileWriteAtV2(other,0,"N",1)==1,"change tee target");
              Close(other);
              require(TerminalFeed(control,TERM_EOF,nullptr,0,0)==S_OK,"finish tee");
            }
            writes=2;
          }
        }
      } else if(child&&cancel&&!cancelAt&&StreamTicks()-begin>30){require(TerminalFeed(control,TERM_CANCEL,nullptr,0,0)==0,"copy cancellation delivered");cancelAt=StreamTicks();}
      Yield(1);
    }
    require(false,"ext2 shell deadline");
  };
  if(streq(mode,"elf-shadow") || streq(mode,"elf-hello") || streq(mode,"elf-installed")){
    if(streq(mode,"elf-installed")){
      command("/home/user/hello-dev.xqtb\n","execution denied");
      command("ls /installed\n","hello-dev.xqtb");
      command("/installed/hello-dev.xqtb\n","Hello, Pavonis!");
      command("export PATH=/boot:/apps:/installed\n",nullptr);
      command("hello-dev\n","Hello, Pavonis!");
      command("/apps/hello.xqtb\n","Hello, Pavonis!");
    }else if(streq(mode,"elf-shadow")){
      command("export PATH=/boot/shadow:/boot\n",nullptr);
      command("elf-crash\n","at 0x40000000 (details: dmesg)");
      require(!includes(shell_output,"user_start"),"invalid symbols ignored");
      command("/boot/elf-crash.xqtb\n","at 0x40000000 in user_start (details: dmesg)");
      command("echo survived\n","survived\n");
    }else{
      command("hello\n","Hello, Pavonis!");
      command("hello.\t\n","Hello, Pavonis!");
      command("hello.xqtb\n","Hello, Pavonis!");
      command("/apps/hello.xqtb\n","Hello, Pavonis!");
      command("/apps/hello\n","not found",false,true);
    }
    Close(control);Close(shell);Close(directory);
    Log("ELF SHELL PASS\n");return 0;
  }
  if(streq(mode,"dmesg")){
    command("/boot/probe.xqtb /udfault\n","crashed: illegal instruction at 0x40");
    require(includes(shell_output,"(details: dmesg)"),"Shell points to log");
    command("status\n","status code=134");
    command("dmesg 100\n","program=probe.xqtb kind=illegal instruction");
    require(includes(shell_output," trace: 0x40"),"reference to faulting instruction");
    command("dmesg\n",nullptr);
    int lines=0;
    for (const char* p=shell_output;*p;++p) if (*p=='\n') ++lines;
    require(lines==20,"default log tail");
    command("dmesg 1\n",nullptr);
    require(strlen(shell_output)>0 && shell_output[strlen(shell_output)-1]=='\n',"single log line");
    command("dmesg -1\n","usage: dmesg");
    Close(control);Close(shell);Close(directory);
    Log("DMESG SHELL PASS\n");return 0;
  }
  if(streq(mode,"chain")) checkChain(command,directory);
  else if(streq(mode,"chain-save")) checkExitCommit(command);
  else if(streq(mode,"redirect")) checkRedirects(command,directory);
  else if(streq(mode,"edit-commit")) {
    command("export PAVONIS_TEST_EDIT_COMMIT=1\n",nullptr);
    command("edit saved\n","* Published, disk commit not confirmed",false,true);
    Log("EDIT COMMIT PASS\n");
  }
  else if(streq(mode,"tee-commit")) {
    command("export PAVONIS_TEST_TEE_COMMIT=1\n",nullptr);
    command("echo abc | tee saved\n","tee: commit error");
    require(includes(shell_output,"abc\n"),"tee forwarded before commit failure");
    command("status\n","status code=1 ");
    Log("TEE COMMIT PASS\n");
  }
  else if(streq(mode,"redirect-failure")) checkRedirectFailure(command,directory);
  else if(streq(mode,"calc")){
    command("calc '2*(3+0.5)'\n","7\n");
    command("calc 0.1+0.2\n","0.3\n");
    command("calc '2^3^2-4/2+1e-2'\n","510.01\n");
    command("calc '-2^2 + 2^-2'\n","-3.75\n");
    command("calc 'sqrt(2)'\n","1.4142135623731\n");
    command("calc 'sin(pi/6)+cos(pi/3)+tan(pi/4)'\n","2\n");
    command("calc 'atan(1)+atan2(1,1)+acos(0)+asin(1)'\n","4.71238898038469\n");
    command("calc 'log(exp(1))+ln(1)+log10(100)+log2(8)+exp2(3)+pow(3,2)'\n","23\n");
    command("calc '1/0'\n","Infinity\n");
    command("calc 'sqrt(-1)'\n","NaN\n");
    command("calc '2+*3'\n","calc: column 3: expected number");
    command("calc '(1+2'\n","calc: column 5: expected ')'");
    command("calc '1e9999'\n","calc: column 1: number out of range");
    Close(control);Close(shell);Close(directory);
    Log("CALC PASS\n");return 0;
  }else if(streq(mode,"ext2-commit-failure")){
    command("touch published\n","save failed",false,true);require(includes(shell_output,"published changes are not confirmed durable"),"commit failure remains distinct from publication");
  }else if(streq(mode,"ext2-cp-change")){
    command("cp change-source changed-target\n","file error -11",false,true);int h=OpenAtV2(directory,"changed-target",FS_READ);char bytes[5]{};require(h>0&&FileReadAtV2(h,0,bytes,4)==4&&streq(bytes,"keep"),"changed source never replaces target");Close(h);
  }else if(streq(mode,"ext2-cat-4096")||streq(mode,"ext2-cat-4097")||streq(mode,"ext2-cat-70000")){
    const char* digits=mode+9;char text[64];copy(text,"cat cat-");copy(text+strlen(text),digits);copy(text+strlen(text),"\n");command(text,nullptr);
    u32 wanted=0;for(const char* p=digits;*p;++p)wanted=wanted*10+(*p-'0');require(strlen(shell_output)==wanted,"cat exact output length");for(u32 i=0;i<wanted;++i)require(shell_output[i]=='Z',"cat exact output bytes");
  }else if(streq(mode,"ext2-review")){
    auto sizes=[&](const char* text,const char* first,const char* row) {
      command(text,first);
      const char* p=shell_output;
      for (const char* q=first;*q;++q) require(*p++==*q,"ls first entries");
      for (u32 i=0;i<180;++i) {
        for (const char* prefix=row;*prefix;++prefix) require(*p++==*prefix,"ls size prefix");
        require(*p++=='0'+(int)(i/100) && *p++=='0'+(int)(i/10%10) &&
                *p++=='0'+(int)(i%10) && *p++=='\n',"ls cross-page tie order");
      }
      require(!*p,"ls each entry once");
    };
    sizes("ls -lS sizes\n","f 1025 z\nf 1024 a\nf 1023 tiny\n","f 2 n");
    sizes("ls -lhS sizes\n","f 1.0KiB z\nf 1.0KiB a\nf 1023B tiny\n","f 2B n");
    sizes("ls -alhS sizes\n","f 2.0KiB .hidden\nf 1.0KiB z\nf 1.0KiB a\nf 1023B tiny\n","f 2B n");
    command("ls -S broken 2>issues\n","a\nz\npipe\n");
    require(streq(shell_output,"a\nz\npipe\n"),"ls missing metadata last");
    command("status\n","status code=1 ");
    expectShellFile(directory,"issues","ls: metadata error -15: pipe (not supported)\n");
    command("ls -S -r broken 2>issues\n","z\na\npipe\n");
    require(streq(shell_output,"z\na\npipe\n"),"ls reverse keeps failed entry last");
    command("export PAVONIS_TEST_LS_SMALL=1\n",nullptr);
    command("ls -S sizes >listing\n","ls: sorting budget exceeded");
    command("status\n","status code=1 ");
    expectShellFile(directory,"listing","");
    command("ls sizes | wc -l\n","183\n");
    command("unset PAVONIS_TEST_LS_SMALL\n",nullptr);
    command("find special -type d 2>find-errors\n","special/sub\n");
    command("ls special\n","sub/");require(includes(shell_output,"line\\x0abreak"),"escaped control name");
    command("ls -l special\n","zz-last");require(includes(shell_output,"? error -15")&&includes(shell_output,"sub/"),"unsupported entry diagnosed and unknown directory resolved");
    command("cat special/link\n","file error -15",false,true);command("cat special/pipe\n","file error -15",false,true);command("cat special/device\n","file error -15",false,true);
    int boot=GrantDirectory("/boot",FS_WORKSPACE_RIGHTS);require(boot==S_DENIED,"boot cannot acquire workspace write rights");boot=GrantDirectory("/boot",FS_READ|FS_LOOKUP);require(boot>0&&OpenAtV2(boot,"forbidden",FS_WRITE,OPEN_CREATE)==S_BADHANDLE,"readonly boot handle cannot write");Close(boot);
  }else if(performance){
    int source=OpenAtV2(directory,"large.bin",FS_READ);FileStatV2 sourceStat{};
    require(source>0&&FileGetStatV2(source,&sourceStat)==0&&sourceStat.length==1280ull*1024*1024&&sourceStat.allocated_bytes>=sourceStat.length,"dense 1280 MiB performance source");Close(source);
    command("cp /boot/readme.txt bootcopy\n",nullptr);
    u32 ticks=StreamTicks();command("cp large.bin large-copy.bin\n",nullptr);
    char elapsed[16];number(StreamTicks()-ticks,elapsed);Log("EXT2 COPY ticks=");Log(elapsed);Log("\n");
  }else if(cold){
    if(streq(mode,"ext2-cold")){int h=OpenAtV2(directory,"wide",FS_READ);FileStatV2 stat{};char data[6]{};require(h>0&&FileGetStatV2(h,&stat)==0&&stat.length==0x100000008ull&&FileReadAtV2(h,0x100000003ull,data,5)==5&&streq(data,"wideA"),"cold wide offset and append");Close(h);}
    if(streq(mode,"ext2-cold")) command("cat cwd-saved\n","first\n");
    command("cat bootcopy\n",nullptr);command("ls -l .\n","large-copy.bin");
  }else{
  command("cat \"spa\t\n","COMPLETION space\n");
  command("cat 'spa\t\n","COMPLETION space\n");
  command("cat space\\ na\t\n","COMPLETION space\n");
  command("cat spzzz\1\1\1\t\n","COMPLETION space\n");
  command("cat /boot/readm\t\n",nullptr);
  command("echo many/com\t\t\n","... more matches");
  command("echo redirected>space\\ na\t\n",nullptr);
  command("cat 'space name'\n","redirected\n");
  command("sta\t 'spa\t\n","/home/user/space name: type=file length=11 ");
  command("help date\n","YYYY-MM-DD HH:MM:SS");
  command("dat\t>stamp\n",nullptr);
  command("status\n","status code=0 ");
  command("cat stamp\n",nullptr);
  const char* layout="YYYY-MM-DD HH:MM:SS\n";
  require(strlen(shell_output)==20,"date length with one LF");
  for (u32 i=0;i<20;++i) {
    char c=shell_output[i];
    require(layout[i]>='A' ? c>='0' && c<='9' : c==layout[i],"date fixed fields");
  }
  command("date | wc\n","1 2 20\n");
  command("date extra >stamp 2>date-error\n",nullptr);
  command("status\n","status code=2 ");
  expectShellFile(directory,"stamp","");
  expectShellFile(directory,"date-error","usage: date [+FORMAT]\n");
  command("rm stamp date-error\n",nullptr);
  checkSystemCommands(command,directory);
  checkShellEnvironment(command,directory);
  checkPathCommands(command,directory);
  command("mkdir lab\n",nullptr);
  static char first[260],second[260],line[1024];
  copy(first,"lab/");copy(second,"lab/");
  for(u32 i=4;i<259;++i){first[i]=second[i]='n';}first[259]=second[259]=0;second[258]='z';
  copy(line,"echo long-name > ");copy(line+strlen(line),first);copy(line+strlen(line),"\n");command(line,nullptr);
  copy(line,"cp ");copy(line+strlen(line),first);copy(line+strlen(line)," ");copy(line+strlen(line),second);copy(line+strlen(line),"\n");command(line,nullptr);
  copy(line,"echo second-name > ");copy(line+strlen(line),second);copy(line+strlen(line),"\n");command(line,nullptr);
  copy(line,"cat ");copy(line+strlen(line),first);copy(line+strlen(line),"\t\n");command(line,"long-name\n");
  copy(line,"cat ");copy(line+strlen(line),second);copy(line+strlen(line),"\t\n");command(line,"second-name\n");
  command("ls -l lab\n",second+4);require(includes(shell_output,first+4),"both full long names listed");
  copy(line,"rm ");copy(line+strlen(line),first);copy(line+strlen(line),"\n");command(line,nullptr);
  copy(line,"rm ");copy(line+strlen(line),second);copy(line+strlen(line),"\n");command(line,nullptr);
  command("echo first > lab/input\n",nullptr);
  command("echo second >> lab/input\n",nullptr);
  command("cp lab/input lab/copy\n",nullptr);
  command("cp lab/input lab/copy\n",nullptr);
  command("cp lab/input lab/input\n","file error",false,true);
  command("cat lab/copy\n","first\nsecond\n");
  command("touch lab/input\n",nullptr);
  command("cat lab/input\n","first\nsecond\n");
  command("mv lab/copy lab/moved\n",nullptr);
  command("ls -l lab\n","moved");
  command("cd lab\n",nullptr);
  command("pwd\n","/home/user/lab\n");
  command("echo $HOME $PWD\n","/home/user /home/user/lab\n");
  command("/boot/hello-fixture.xqtb persist\n","cwd saved");
  command("cd missing/..\n","cd failed");
  command("pwd\n","/home/user/lab\n");
  command("cd /\n",nullptr);
  command("cd -\n",nullptr);command("pwd\n","/home/user/lab\n");command("cd ~\n",nullptr);
  command("cd lab/input/..\n","cd failed");command("pwd\n","/home/user\n");
  command("cp /boot/readme.txt lab\n",nullptr);command("rm lab/readme.txt\n",nullptr);
  command("sleep 0 && echo awake\n","awake\n");
  command("sleep 4294967295 || echo invalid\n","invalid\n");
  command("date +%Y%m%d%H%M%S%% | wc -c\n","16\n");
  command("date +%Q || echo invalid\n","invalid\n");
  command("cal 2 2000\n","27 28 29\n");
  command("cal 2 1900\n","25 26 27 28\n");
  command("seq 3 -2 -1\n","3\n1\n-1\n");
  command("seq 1 0 2 || echo invalid\n","invalid\n");
  command("seq 2147483648 || echo invalid\n","invalid\n");
  command("basename /path/test///; dirname /file; dirname ''\n","test\n/\n.\n");
  command("which pwd; which ls; which gcmd.xqtb\n","/boot/gcmd.xqtb\n");
  require(includes(shell_output,"pwd (builtin)") && includes(shell_output,"ls (gcmd)"),"which routing");
  command("which absent-command || echo missing\n","missing\n");
  command("time seq 3 | grep 5 >timed || echo $?\n","real ");
  require(includes(shell_output,"1\n"),"time preserves condition");
  expectShellFile(directory,"timed","");
  command("rm timed\n",nullptr);
  command("sync\n","unknown command");
  command("cp /boot/readme.txt bootcopy\n",nullptr);
  command("cp large.bin large-copy.bin\n",nullptr);
  command("cp large.bin cancelled.bin\n",nullptr,true);
  require(OpenAtV2(directory,"cancelled.bin",FS_READ)==S_NOTFOUND,"canceled cp never publishes");
  command("echo keep > full-target\n",nullptr);
  int filler=OpenAtV2(directory,"fill-space",FS_WRITE,OPEN_CREATE|OPEN_EXCLUSIVE);require(filler>0,"space fixture create");
  for(u32 at=0;at<4u*1024*1024;at+=FILE_V2_IO_MAX){require(FileWriteAtV2(filler,at,shell_output,FILE_V2_IO_MAX)==(int)FILE_V2_IO_MAX,"space fixture allocation");}Close(filler);
  command("cp large.bin full-target\n","file error",false,true);command("cat full-target\n","keep\n");
  command("rm fill-space\n",nullptr);command("rm full-target\n",nullptr);
  command("rm lab/moved\n",nullptr);
  command("rm lab/input\n",nullptr);
  command("rmdir lab\n",nullptr);
  }
  Close(control);Close(shell);Close(directory);
  Log("EXT2 CANDIDATE SHELL PASS\n");return 0;
}
#endif
