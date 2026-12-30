#include <assert.h>
#include "../../user/platform/include/name_match.h"
#include "../../user/commands/find_args.h"
#include <stdio.h>
#include <string.h>
#include "../../user/shell/pvsh_parse.h"
#include "../../user/commands/filter_args.h"
#include "../../user/commands/ls_options.h"
#include "../../user/commands/path_args.h"
#include <string>
#include <stdlib.h>
#include "../../user/shell/shell_alias_load.h"
namespace nick=pavonis::aliases;
#include "../../user/commands/pavofetch.h"
static int lookups;
static char* lookup(const char* name) {
  ++lookups;
  static char value[]="x | y; z";
  return strcmp(name,"MSG")?nullptr:value;
}
#include "../../user/shell/shell_highlight.h"
int main(int argc,char** argv) {
  using namespace pavonis::colors;
  Palette palette;
  if (argc==2 && (!strcmp(argv[1],"layout") || !strcmp(argv[1],"highlight"))) {
    if (!strcmp(argv[1],"layout")) {
      using namespace pavonis::fetch;
      pavonis::cpu::Name cpu{};
      cpu.assign("   \033\t",5);
      assert(!cpu.brand && !cpu.text[0]);
      cpu.assign("  QEMU\033  CPU    ",16);
      assert(!strcmp(cpu.text,"QEMU CPU"));
      Display screen{};
      screen.configure("107",32);
      const Field field={"CPU","123456789012345678901234567890123456789012345678"};
      std::string out;
      auto sink=[&](const char* p,u32 size) { out.append(p,size); return 0; };
      assert(!render(screen,&field,1,sink));
      assert(out.find("CPU:")>out.rfind('#') && out.find("123456789012345678...")!=std::string::npos);
      out.clear();
      assert(!render({},&field,1,sink) && out=="CPU: "+std::string(field.value)+"\n");
    }
    TerminalEdit frame{};
    auto make=[&](std::string cmd) {
      const std::string raw="pvsh:~ $ "+cmd;
      frame.size=sizeof(frame); frame.version=3; frame.bytes=raw.size(); frame.cursor=9;
      memcpy(frame.text,raw.data(),raw.size());
      highlight(frame,9,palette);
      assert(!memcmp(frame.text,raw.data(),raw.size()) && terminal_edit_valid(&frame));
    };
    make("cat a | grep -i \"x$HOME\" >f");
    if (!strcmp(argv[1],"layout")) {
      assert(sizeof(frame)==1436);
      auto valid=[&](){return terminal_edit_valid(&frame);};
      frame.version=2; assert(!valid()); frame.version=3;
      frame.styles[0].background=8; assert(!valid()); frame.styles[0].background=0;
      frame.styles[1].end=5; assert(!valid());
      make("a"); frame.runs=65; assert(!valid());
      make("a"); frame.styles[frame.runs-1].end++; assert(!valid());
      make("a"); frame.styles[0].foreground=16; assert(!valid());
      make("\xc3\xa9"); frame.styles[frame.runs-2].end=10; assert(!valid());
      return 0;
    }
    auto fg=[&](int i) {
      for (u32 r=0;r<frame.runs;r++) {
        if (i+9<frame.styles[r].end) { return (int)frame.styles[r].foreground; }
      }
      return -1;
    };
    assert(fg(-9)==10 && fg(-4)==11 && fg(0)==10 && fg(4)==7 && fg(6)==15);
    assert(fg(8)==10 && fg(13)==11 && fg(16)==14 && fg(18)==13 && fg(25)==15);
    make("unknown -- -a 'open $x"); assert(fg(0)==7 && fg(11)==7 && fg(20)==14);
    assert(!nick::load("ll=ls -l",8).error);
    make("ll|"); assert(fg(0)==10 && fg(2)==15);
    nick::reset();
    make("DIR|"); assert(fg(0)==10 && fg(3)==15);
    std::string many;
    for (int i=0;i<100;i++) { many+="ls;"; }
    make(many); assert(frame.runs==1 && fg(0)==7);
    return 0;
  }
  auto read=[&](const std::string& s){ return load(s.data(),s.size(),palette); };
  if (argc==2 && !strcmp(argv[1],"palette")) {
    const u8 expected[]={7,0,10,11,10,7,11,14,13,15,12,14,10};
    assert(!memcmp(expected,palette.index,Count));
    std::string all;
    for (int i=0;i<16;i++) {
      all+=std::string(names[i])+" ";
      assert(!read(std::string("text=")+names[i]).error && palette.index[Text]==i);
      assert(bool(read(std::string("background=")+names[i]).error)==(i>=8));
    }
    assert(all=="black blue green cyan red magenta brown lightgray darkgray lightblue lightgreen lightcyan lightred lightmagenta yellow white ");
    assert(!read("text=blue\nbackground=blue").error && palette.index[Text]==palette.index[Background]);
    return 0;
  }
  if (argc==2 && !strcmp(argv[1],"config")) {
    auto loadAliases=[](const std::string& file) { return nick::load(file.data(),file.size()); };
    std::string chain="a0=echo fixed\n";
    for (int i=1;i<=300;++i) {
      chain+="a"+std::to_string(i)+"=a"+std::to_string(i-1)+"\n";
    }
    assert(!loadAliases(chain).error && nick::active.count==301);
    assert(nick::active.find("a300")->fixed==1);
    assert(!loadAliases("ll=DIR -l\nDIR=ls -a\nsay=echo hi\nx=say there\n").error);
    assert(loadAliases("ok=ls\nbad=no-such-command").row==2);
    assert(loadAliases("a=b\nb=a").row==1);
    assert(loadAliases("a=ls\na=cat").row==2);
    for (const char* bad:{"ls=cat","aliases=ls","colors=ls","a=","a=a","a=ls | cat","a=echo $HOME",
                          "a=echo hi;ls","a=ls >x","a=echo 'two words'","a/b=ls"}) {
      assert(loadAliases(bad).row==1);
    }
    assert(loadAliases("long=echo "+std::string(1020,'a')).row==1);
    assert(loadAliases(std::string(4097,'#')).error);
    assert(nick::active.find("ll")->fixed==2);
    ShellPlan plan{};
    ShellWords cmd{},paths{};
    char buf[1024],dest[1024];
    auto expandAlias=[&](const char* raw,u32 cap=1024) {
      assert(shell_plan(raw,strlen(raw),plan));
      const auto& stage=plan.stages[0];
      assert(!shell_expand(raw,plan,stage,cmd,paths,buf,dest,sizeof(buf),lookup,0));
      return nick::active.expand(raw,plan,stage,cmd,cap);
    };
    assert(!expandAlias(">ll ll 'a b'") && cmd.argc==4 && !strcmp(dest,"ll"));
    assert(!memcmp(buf,"ls\0-a\0-l\0a b\0",13) && !strcmp(buf+cmd.offsets[3],"a b"));
    assert(!expandAlias("x ll") && !memcmp(buf,"echo\0hi\0there\0ll\0",17));
    assert(expandAlias("x ll",20)==-2);
    for (auto raw:{"'ll'","l\"l\"","\\ll","./ll","echo ll"}) {
      assert(!expandAlias(raw) && cmd.argc<=2);
    }
    assert(!loadAliases(std::string(4096,'#')).error && !nick::active.find("ll"));
    assert(!strcmp(nick::active.find("DIR")->command,"ls"));
    assert(!read("# bad=x=y; exit\r\n \t\nprompt\t = red # ==\npath=cyan").error);
    assert(palette.index[Prompt]==4 && palette.index[Path]==3);
    for (auto bad:{"x","=black","text=","prompt=red","Text=black","path=Red","path=a=b","path='$a'"}) {
      assert(read(std::string("prompt=white\r\n# ignored\n\n")+bad).row==4);
      assert(palette.index[Prompt]==4);
    }
    assert(!read("").error && palette.index[Prompt]==10);
    assert(!read(std::string(4096,'#')).error && read(std::string(4097,'#')).error);
    return 0;
  }
  if (argc==2) {
    using Op=ShellOp;
    ShellPlan p{};
    auto parse=[&](const char* text){return shell_plan(text,strlen(text),p);};
    if (!strcmp(argv[1],"quotes")) {
      // help NAME must resolve exactly one catalog entry with a matching usage line.
      for (const auto& item:shell_commands) {
        assert(*item.name && shell_command(item.name)==&item);
        const size_t n=strlen(item.name);
        assert(item.usage && !strncmp(item.usage,item.name,n));
        assert(!item.usage[n] || item.usage[n]==' ');
        assert(item.details && *item.details);
      }
      using pavonis::names::match;
      assert(match("a?b",3,"a你b") && match("?",1,"\xf0\x9f\x98\x80"));
      assert(!match("?",1,"\xc0\x80") && match("??",2,"\xc0\x80"));
      assert(match("*a*b?",5,"aaa你bx") && !match("*",1,"a/b"));
      const char* mixedPattern=R"(echo "*"?\* '$?' *.txt >"?"*)";
      assert(parse(mixedPattern));
      ShellWords av{},red{};
      char bytes[128],redirectBytes[128];
      u8 mask[256]{};
      assert(!shell_expand(mixedPattern,p,p.stages[0],av,red,bytes,redirectBytes,128,lookup,0,mask));
      assert(match(bytes+av.offsets[1],3,"*你*",mask+av.offsets[1]));
      assert(!match(bytes+av.offsets[1],3,"abc",mask+av.offsets[1]));
      assert(!mask[128] && mask[129] && mask[av.offsets[3]]);
      finding::Options find;
      const char* select[]={"find","logs","-type","f","-name","*.txt","-maxdepth","0"};
      assert(finding::parse(8,select,find) && !find.depth && find.type=='f');
      assert(!finding::parse(7,select,find));
      path_args::Options pathOptions{};
      const char* operands[]={"mkdir","-p","--","-one","two"};
      auto mkdirKind=path_args::kind(nick::active.find("md")->command);
      assert(path_args::parse(mkdirKind,5,operands,pathOptions) && pathOptions.parents && pathOptions.first==3);
      assert(!path_args::parse(mkdirKind,3,operands,pathOptions));
      for (auto cmd : {"touch","rm","rmdir"}) {
        auto k=path_args::kind(cmd);
        assert(!path_args::parse(k,5,operands,pathOptions));
        assert(path_args::parse(k,4,operands+1,pathOptions) && !pathOptions.parents && pathOptions.first==2);
        assert(!path_args::parse(k,1,operands,pathOptions));
      }
      operands[1]="-r";
      assert(path_args::parse(path_args::kind("rm"),5,operands,pathOptions) && pathOptions.recursive);
      assert(path_args::parse(path_args::kind("cp"),5,operands,pathOptions) && pathOptions.recursive);
      assert(!path_args::parse(path_args::kind("cp"),4,operands,pathOptions));
      listing::Options ls;
      const char* options[]={"ls","-al","-hSr","--","-folder","extra"};
      assert(listing::parse(5,options,ls) && ls.path==4 && ls.all && ls.longForm && ls.human && ls.size && ls.reverse);
      assert(listing::parse(6,options,ls) && ls.path==4);
      for (const char* bad : {"-h","-r","-lhr","-Sh","-t","-"}) {
        options[1]=bad;
        assert(!listing::parse(2,options,ls));
      }
      auto scaled=[](u64 n,u32 whole,u32 tenth,u32 unit) {
        auto s=listing::scaled(n);
        assert(s.whole==whole && s.tenth==tenth && s.unit==unit);
      };
      scaled(0,0,0,0); scaled(1023,1023,0,0); scaled(1024,1,0,1);
      scaled(1280,1,3,1); scaled(1048575,1,0,2); scaled(1048576,1,0,2);
      scaled(1ull<<40,1,0,4); scaled(~0ull,16,0,6);
      filter_args::Inputs inputs{};
      const char* mixed[]={nick::active.find("CAT")->command,"--","-","-name","./-"};
      assert(filter_args::parse(5,mixed,inputs) && inputs.first==2 && inputs.hasFiles());
      assert(filter_args::parse(3,mixed,inputs) && !inputs.hasFiles());
      const char* recursive[]={"grep","-rinc","key","logs"};
      assert(filter_args::parse(4,recursive,inputs) && inputs.recursive && inputs.multiple());
      const char* tree[]={"ls","-Ral","logs"};
      assert(listing::parse(3,tree,ls) && ls.recursive && ls.all && ls.longForm);
      const char* pattern[]={"grep","--","-x","-","-"};
      assert(filter_args::parse(5,pattern,inputs) && inputs.first==3 && !inputs.hasFiles());
      assert(!strcmp(inputs.pattern,"-x") && !filter_args::parse(2,pattern,inputs));
      const char* invalid[]={"wc","-unknown"};
      assert(!filter_args::parse(2,invalid,inputs));
      assert(filter_args::parse(1,invalid,inputs) && !inputs.hasFiles());
      const char* range[]={"tail","-n","4294967295","--","-rows","more"};
      assert(filter_args::parse(1,range,inputs) && inputs.lines==10 && !inputs.hasFiles());
      assert(filter_args::parse(5,range,inputs) && inputs.first==4 && inputs.lines==~0u && inputs.hasFiles());
      assert(!filter_args::parse(6,range,inputs) && !filter_args::parse(2,range,inputs));
      for (const char* bad : {"","-1","+1","3x","4294967296"," 1"}) {
        range[2]=bad;
        assert(!filter_args::parse(3,range,inputs));
      }
      const char* zero[]={"head","-n","00","-"};
      assert(filter_args::parse(4,zero,inputs) && !inputs.hasFiles() && !inputs.lines);
      const char* grep[]={"grep","-iv","-nc","--","-key","-","-file"};
      assert(filter_args::parse(7,grep,inputs) && inputs.number && inputs.count);
      assert(inputs.ignoreCase && inputs.invert && !strcmp(inputs.pattern,"-key"));
      assert(inputs.first==5 && inputs.multiple() && inputs.hasFiles());
      assert(!filter_args::parse(4,grep,inputs));
      const char* wc[]={"wc","-ccl","-w","-"};
      assert(filter_args::parse(4,wc,inputs) && inputs.columns==7 && !inputs.hasFiles());
      const char* cat[]={"cat","-n","--","-n"};
      assert(filter_args::parse(4,cat,inputs) && inputs.number && inputs.first==3 && inputs.hasFiles());
      const char* stat[]={"stat","--","-name","./-","-"};
      assert(shell_command("stat")->kind==2 && filter_args::kind("status")==filter_args::Kind::Other);
      assert(!filter_args::parse(1,stat,inputs) && !filter_args::parse(2,stat,inputs));
      assert(filter_args::parse(4,stat,inputs) && inputs.first==2 && inputs.multiple() && inputs.hasFiles());
      assert(!filter_args::parse(5,stat,inputs));
      const char* grouped[]={"uniq","-c","--","-names","extra"};
      assert(filter_args::parse(4,grouped,inputs) && inputs.count && inputs.hasFiles());
      assert(!filter_args::parse(5,grouped,inputs));
      const char* sorted[]={"sort","-r","-","extra"};
      assert(filter_args::parse(3,sorted,inputs) && inputs.reverse && !inputs.hasFiles());
      assert(!filter_args::parse(4,sorted,inputs));
      const char* tee[]={"tee","-a","--","-name","extra"};
      assert(filter_args::parse(4,tee,inputs) && inputs.append && inputs.first==3 && inputs.hasFiles());
      assert(!filter_args::parse(1,tee,inputs) && !filter_args::parse(5,tee,inputs));
      tee[3]="-";
      assert(!filter_args::parse(4,tee,inputs));
      for (const char* cmd : {"cat","grep","wc","head","tail","uniq","sort","tee"}) {
        const char* bad[]={cmd,"-nz","a"};
        assert(!filter_args::parse(3,bad,inputs));
      }
      const std::string text=R"(echo 'a|b' "c&d" \| \& a\;b "$?" '$?' "\$?" "" "$MSG" ${MSG} | cat <"a b" & )";
      auto raw=text;
      assert(parse(raw.c_str()) && p.count==1 && p.pipes[0].count==2 && p.pipes[0].next==Op::Background);
      assert(!lookups);
      ShellWords w{},paths{};
      char buf[1024],targets[1024];
      auto expand=[&](u32 i,u32 cap=1024) {
        return shell_expand(raw.c_str(),p,p.stages[i],w,paths,buf,targets,cap,lookup,17);
      };
      assert(!expand(0) && lookups==2 && !paths.argc);
      const char* expected[]={"echo","a|b","c&d","|","&","a;b","17","$?","$?","","x | y; z","x | y; z"};
      assert(w.argc==sizeof(expected)/sizeof(*expected));
      for(u32 i=0;i<w.argc;++i) assert(!strcmp(w.bytes+w.offsets[i],expected[i]));
      assert(!expand(1) && w.argc==1 && paths.argc==1 && !strcmp(paths.bytes,"a b"));
      assert(raw==text && expand(1,3)==-2);
      raw=R"(echo \$?)";
      assert(parse(raw.c_str()) && !expand(0) && !strcmp(buf+w.offsets[1],"$?"));
      raw=R"(>a echo a2>b "2">c 2 >d \2>e 2>&1)";
      assert(parse(raw.c_str()) && !expand(0) && w.argc==5 && paths.argc==5);
      assert(!strcmp(buf+w.offsets[1],"a2"));
      for(u32 i=0;i<5;++i) assert(targets[paths.offsets[i]]=="abcde"[i]);
    } else {
      assert(!strcmp(argv[1],"syntax"));
      assert(parse("a||b|c&&d; e") && p.count==4);
      assert(p.pipes[0].next==Op::Or && p.pipes[1].next==Op::And && p.pipes[2].next==Op::Sequence);
      assert(p.pipes[1].first==1 && p.pipes[1].count==2 && p.pipes[3].first==4);
      assert(p.tokens[1].begin==1 && p.tokens[1].end==3 && p.tokens[p.stages[4].first].begin==11);
      assert(parse("a|b|c|d|e|f|g|h|i; j;") && p.pipes[0].count==9);
      assert(parse("a|b>f") && parse(">f && echo ok") && parse("echo ok && #"));
      assert(parse("cmd 0<i 1>o 1>>a 2>e 2>>f 2>&1|b"));
      assert(p.tokens[11].op==Op::Merge && p.tokens[11].end-p.tokens[11].begin==4);
      assert(!parse("a&&") && p.error==3);
      assert(!parse("a | | b") && p.error==4);
      assert(!parse("a; b ${}") && p.error==5);
      const char* invalid[]={"|a","a|","a|&","a & b","a;b&","a && b &","a||","a;;b","a; ;pwd",
        "a|>f",">f &","a 12>f","a 3>f","a 1<f","a 0>f","a >&1",
        "a 2>&1x","a 2>&10","a 2>&1''","a 2>&2","a <<f","a >","a > | b","a || 'b","a; b ${x","a && $("};
      for(auto* input:invalid) assert(!parse(input));
      std::string full="x";
      while(full.size()<1023) full+=";x";
      assert(parse(full.c_str()) && p.count==512);
      assert(!parse((full+";").c_str()));
    }
    return 0;
  }
  ShellWords w;
  const char *input = "echo '' \"a b\" c\\ d 你好";
  assert(shell_parse(input, (u32)strlen(input), &w) == 0 && w.argc == 5);
  assert(!strcmp(w.bytes + w.offsets[1], ""));
  assert(!strcmp(w.bytes + w.offsets[2], "a b"));
  assert(!strcmp(w.bytes + w.offsets[3], "c d"));
  assert(!strcmp(w.bytes + w.offsets[4], "你好"));
  assert(shell_parse("echo 'x", 7, &w) < 0);
  assert(shell_parse("echo | cat", 10, &w) < 0);
  const char trailing_slash[] = {'e', 'c', 'h', 'o', ' ', '\\', 0};
  assert(shell_parse(trailing_slash, 6, &w) < 0);
  assert(shell_parse("echo '*|$'", 10, &w) == 0);
  assert(shell_parse("a\0b", 3, &w) < 0);
  assert(shell_parse(" \t ", 3, &w) == 0 && w.argc == 0);
  assert(shell_parse("a a a a a a a a a a a a a a a a a", 33, &w) == 0 && w.argc==17);
  assert(shell_parse("echo a\"b\"c", 10, &w) == 0);
  assert(!strcmp(w.bytes + w.offsets[1], "abc"));
  i32 n;
  assert(shell_integer("-2147483648", &n) == 0 && n == (-2147483647 - 1));
  assert(shell_integer("2147483648", &n) < 0);
  assert(shell_integer("1x", &n) < 0);
  assert(shell_integer("", &n) < 0);
  char maximum[256];
  memset(maximum, 'a', 255);
  maximum[255] = 0;
  assert(shell_parse(maximum, 255, &w) == 0 && w.used == 256);
  assert(shell_integer("2147483647", &n) == 0 && n == 2147483647);
  assert(shell_integer("-2147483649", &n) < 0);
  puts("PVSH PARSER PASS");
  return 0;
}
