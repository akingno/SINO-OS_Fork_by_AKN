#include "../platform/include/process_info.h"
#include "../platform/include/clock_text.h"
#include "../platform/include/sdk.h"
#include "../platform/include/stream.h"
#include "../commands/shell_text.h"
#include "../platform/include/output.h"
#include "../platform/include/status_text.h"
#include "../platform/lib/elf_symbols.h"
#include "pvsh_parse.h"
#include "../commands/shell_echo.h"
#include "../commands/filter_args.h"
#include "../commands/ls_options.h"
#include "../commands/find_args.h"
#include "../commands/du_args.h"
#include "../commands/path_args.h"
#include "../commands/shell_banner.h"
#include "../platform/include/line_edit.h"
#include "../platform/include/fs_client.h"
#include "shell_completion.h"
#include "shell_highlight.h"
#include "shell_alias_load.h"
namespace shade=pavonis::colors;
static shade::Palette palette;
static bool colorConsole;
static shade::Role messageRole=shade::Text;
#define SHELL_PATH_BYTES FILE_V2_PATH_BYTES
static pavonis::fs_client::Session filesystem;
static pavonis::file_v2::NativeTransport transport;
static pavonis::file_v2::Client<pavonis::file_v2::NativeTransport> files(transport);
static int raw_path(const char* base,const char* input,char* out) {return pavonis::fs_client::join_path(base,input,out,SHELL_PATH_BYTES);}
static CliInfo cli;
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
static bool batch;
#endif
static ShellWords words,targets;
static ShellPlan parsed;
static const char** args;
static char* expanded;
static int path_prefix(const char*, const char*);
static int terminal, root, writable, homeDirectory;
static const char* shellMode;
static char cwd[SHELL_PATH_BYTES];
static char (*history)[SHELL_LINE];
static u32 history_total, history_count;
#include "shell_history.h"
static i32 last_code, last_start;
static u32 last_reason = PROCESS_EXITED;
static char input[64];
static u32 position, available;
static LineEditor editor;
#define line editor.text
#define length editor.length
static int recall = -1, rejected;
static char draft[SHELL_LINE];
// VGA color index to ANSI color digit.
using branding::ansi;
static int paint(u32 handle,const void* data,u32 size,u8 fg,u8 bg=palette.index[shade::Background]) {
  if (!colorConsole || (handle!=cli.out && handle!=cli.err) || (fg==7 && bg==0)) {
    return shell_write(handle,data,size);
  }
  char seq[]="\033[30;40m";
  if (fg>=8) { seq[2]='9'; }
  seq[3]+=(char)ansi[fg%8]; seq[6]+=(char)ansi[bg];
  int rc=StreamWriteAll(handle,seq,sizeof(seq)-1);
  if (rc>=0) { rc=shell_write(handle,data,size); }
  int reset=StreamWriteAll(handle,"\033[0m",4);
  return rc<0 ? rc : reset;
}
static void put(const char *text,shade::Role role=messageRole) {
  if (paint(cli.out,text,strlen(text),palette.index[role])<0) { Exit(1); }
}
// The lettering has fixed colors, only its background follows the palette.
static void show_banner() {
  for (const char* row : branding::banner) {
    while (*row) {
      const char ring=*row;
      char text[branding::BANNER_WIDTH];
      u32 n=0;
      for (; *row==ring || *row==' '; ++row) { text[n++]=*row==' ' ? ' ' : '#'; }
      const u8 color=branding::ink(ring,palette.index[shade::Background]);
      if (paint(cli.out,text,n,color)<0) { Exit(1); }
    }
    put("\n",shade::Text);
  }
}
static void integer(i32 value, shade::Role role=messageRole) {
  u32 magnitude = (u32)value;
  if (value < 0) {
    put("-",role);
    magnitude = 0u - magnitude;
  }
  char text[12];
  number(magnitude, text);
  put(text,role);
}
static void edit_failure(const char *stage, int error) {
  char n[12];
  Log(stage);
  if (error < 0) {
    Log("-");
    number(0u - (u32)error, n);
  } else
    number((u32)error, n);
  Log(n);
  Log("\n");
  Exit(1);
}
enum class EditAction : u32 { Preview=0, Commit=1, Clear=2 };
enum class ClearContent : u8 { Empty, Input };

static u32 terminalColumns() {
  TerminalInfo info{};
  return TerminalGetInfo(terminal,&info)==S_OK ? info.width : 1;
}
static void compose_input(TerminalEdit& frame) {
  const bool home = path_prefix(cwd,"home/user");
  copy(frame.text, home ? "pvsh:~" : "pvsh:/");
  const char* display=home ? cwd+9 : cwd;u32 bytes=strlen(display);
  const u32 width=terminalColumns();
  const u32 available=width>12 ? width-12 : 0;
  // Reserve all input bytes, prompt punctuation, ellipsis and NUL.
  const u32 budget=sizeof(frame.text)-SHELL_LINE-12;
  u32 used=0,tail=bytes;
  while (tail && bytes-tail<budget) {
    u32 first=tail-1;
    while (first && ((u8)display[first]&192)==128) { --first; }
    u32 cp=0;
    const u32 n=text_cell::decode([&](u32 i){ return (u8)display[first+i]; },tail-first,cp);
    used+=n ? text_cell::width(cp) : tail-first;
    if (used>available || bytes-first>budget) { break; }
    tail=first;
  }
  if (tail) { display+=tail; copy(frame.text+strlen(frame.text),"..."); }
  copy(frame.text + strlen(frame.text), display);
  copy(frame.text + strlen(frame.text), " $ ");
  u32 prefix = strlen(frame.text);
  for (u32 i=0;i<prefix;i++)
    if ((u8)frame.text[i]<32 || frame.text[i]==127) frame.text[i]='?';
  copy(frame.text + prefix, line);
  frame.bytes = prefix + length;
  frame.cursor = prefix + editor.cursor;
  if (colorConsole) { shade::highlight(frame,prefix,palette); }
}
static int submit_edit(EditAction action, ClearContent content) {
  static TerminalEdit frame;
  memset(&frame,0,sizeof(frame));
  frame.action=static_cast<u32>(action);
  if (content==ClearContent::Input) { compose_input(frame); }
  int s = TerminalEditSend(terminal, &frame);
  return s<0 ? s : TerminalEditWait(terminal);
}
static void render_edit(EditAction action=EditAction::Preview) {
  const int rc=submit_edit(action,ClearContent::Input);
  if (rc<0) { edit_failure("SHELL EDIT ",rc); }
}
// Commands clear before any subsequent output. Ctrl+L redraws in the same frame.
static int clear_display(ClearContent content=ClearContent::Empty) {
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
  if (batch) { return S_OK; } // A one-shot command has no local edit surface.
#endif
  return submit_edit(EditAction::Clear,content);
}
static void prompt(void) {
  int mode = TerminalMode(terminal, 0);
  if (mode < 0)
    edit_failure("SHELL RAW MODE ", mode);
  render_edit();
}
enum class Welcome : u8 { Startup, Redisplay };
static int welcome(Welcome mode) {
  TerminalInfo display{};
  const int info=TerminalGetInfo(terminal,&display);
  if (info<0) { return info; }
  if (mode==Welcome::Redisplay) {
    const int rc=clear_display();
    if (rc<0) { return rc; }
  }
  if (colorConsole) {
    // A newline fills the next line with the Shell background, but the first
    // line is older than the palette. Disk notices above it must stay.
    char fill[]="\033[40m\033[K\033[0m";
    fill[3]+=(char)ansi[palette.index[shade::Background]];
    const int rc=StreamWriteAll(cli.out,fill,sizeof(fill)-1);
    if (rc<0) { return rc; }
  }
  if (display.width>=branding::BANNER_WIDTH && display.height>=branding::eyeHeight+4) { show_banner(); }
  put(branding::shell,shade::Text);
  put("\n",shade::Text);
  put(branding::product,shade::Text);
  put(" ",shade::Text);
  put(branding::arch,shade::Text);
  put(" | ",shade::Text);
  integer((i32)display.width,shade::Text);
  put(" x ",shade::Text);
  integer((i32)display.height,shade::Text);
  put(writable ? "\n~ = /home/user (read-write)\n"
               : "\n~ = /home/user (read-only)\n",shade::Text);
  put("Type help for commands.\n",shade::Text);
  return S_OK;
}
static ProcessCompletion last_completion;
// status can succeed while retaining a previous failure for $?.
static struct { i32 condition; bool stop; } execution;
static void status(i32 code, u32 reason, i32 startup) {
  last_completion = {};
  execution.condition=code;
  last_code = code;
  last_reason = reason;
  last_start = startup;
}
static void cancelLine() {
  put("canceled\n");
  status(130,PROCESS_CANCELED,0);
  execution.stop=true;
}
static bool interrupted() {
  if (TakeShellInterrupt()!=S_INTERRUPTED) return false;
  cancelLine();
  return true;
}
static int usage(u32 minimum, u32 maximum) {
  if (words.argc >= minimum && words.argc <= maximum)
    return 0;
  put("usage error\n");
  status(2, PROCESS_EXITED, 0);
  return -1;
}
static void start_error(int error) {
  put(error == S_NOTFOUND ? "not found " : error == S_DENIED ? "execution denied " : "start failed ");
  integer(error);
  put(" ("); put(StatusText(error)); put(")\n");
  status(error == S_NOTFOUND ? 127 : 126, 0, error);
}
// Resolve every PATH candidate through the same process root and mount policy.
template<class Try>
static int pathCandidates(const char* name,Try attempt) {
  if (!*name) return S_NOTFOUND;
  bool suffix=true;
  for (const char* p=name;*p;++p) {
    if (*p=='/') return S_DENIED;
    if (*p=='.') suffix=false;
  }
  const char* path=getenv("PATH");
  bool denied=false;
  while (path && *path) {
    const char* dir=path;
    while (*path && *path!=':') ++path;
    u32 len=path-dir;
    if (*path) ++path;
    if (!len) continue;
    static char candidate[SHELL_PATH_BYTES];
    if (len+strlen(name)+2>sizeof(candidate)) return S_NAMETOOLONG;
    memcpy(candidate,dir,len);
    if (candidate[len-1]!='/') candidate[len++]='/';
    copy(candidate+len,name);
    int h=attempt(candidate);
    if (h==S_DENIED) denied=true; else if (h!=S_NOTFOUND) return h;
    if (suffix && strlen(candidate)+6<=sizeof(candidate)) {
      copy(candidate+strlen(candidate),".xqtb");
      h=attempt(candidate);
      if (h==S_DENIED) denied=true; else if (h!=S_NOTFOUND) return h;
    }
  }
  return denied ? S_DENIED : S_NOTFOUND;
}
static int searchPath(ProcessCreateSpec& spec,u32& pid) {
  return pathCandidates(args[0],[&](const char* candidate) {
    spec.path=(u32)candidate;
    return CreateProcessVector(&spec,&pid,words.argc,args);
  });
}
static int path_prefix(const char *path, const char *prefix) {
  while (*prefix)
    if (*path++ != *prefix++)
      return 0;
  return !*path || *path == '/';
}
static const char* expand_home(const char* path) {
  if (!path_prefix(path,"~")) return path;
  static char expanded_home[SHELL_PATH_BYTES];
  if (strlen(path)+9 >= sizeof(expanded_home)) return nullptr;
  copy(expanded_home,"/home/user");
  copy(expanded_home+10,path+1);
  return expanded_home;
}
static int shell_path(const char *path, char out[SHELL_PATH_BYTES]) {
  path=expand_home(path);
  return path ? raw_path(cwd, path, out) : S_NAMETOOLONG;
}
static const char *argument(u32 index) {
  return args[index];
}
static int writable_session(void) {
  if (writable)
    return 1;
  put("read-only session\n");
  status(1, PROCESS_EXITED, 0);
  return 0;
}
#include "shell_config.h"
namespace settings=pavonis::settings;
namespace nick=pavonis::aliases;
#include "shell_redirect.h"
#include "shell_glob.h"
#include "shell_display.h"
#include "shell_jobs.h"
void ShellDisplay::catalog() {
  const u32 width=terminalColumns();
  put("Commands: help NAME for purpose, parameters and options.\n");
  const u32 kinds[] = {0, 1, 2, 5, 6};
  const char *labels[] = {"Shell", "Text/system", "Read files",
      "Workspace (write session)", "Applications"};
  for (u32 group = 0; group < sizeof(kinds) / sizeof(*kinds); group++) {
    put(labels[group]);
    put(":\n  ");
    u32 columns = 2;
    for (u32 i = 0; i < sizeof(shell_commands) / sizeof(*shell_commands); i++) {
      const ShellCommand *item = shell_commands + i;
      if (item->kind != kinds[group]) continue;
      u32 count = strlen(item->name);
      if (columns>2 && columns+count+1>width) { put("\n  "); columns = 2; }
      put(item->name); put(" "); columns += count + 1;
    }
    put("\n");
  }
  put("echo text > path / >> path: truncate / append to a file.\n");
  put("Redirect pwd, help, env, history, status, jobs, colors or aliases with >, >>, 2> or 2>&1.\n");
  put("Display builtins can start a foreground pipeline. Try history | grep ls.\n");
  put("Use | for pipelines. Paths expand * and ? outside quotes. Try ls *.txt.\n");
  put("Use ; for sequence, && on success, || on failure. $? is the last status.\n");
  put("cmd & runs a worker in background. Ctrl+Z stops the foreground job.\n");
  put("Type aliases to list active shortcuts. ~ = /home/user\n");
  put("Scroll history: Shift+PageUp / Shift+PageDown.\n");
}
static bool displayCommand(const char* cmd) {
  return (settings::find(cmd) && words.argc==1) || streq(cmd,"pwd") || streq(cmd,"help") || streq(cmd,"which") || (streq(cmd,"history") && words.argc==1) ||
         streq(cmd,"env") || streq(cmd,"status") || streq(cmd,"jobs");
}
int ShellDisplay::run(const char* command) {
  if (streq(command,"which")) {
    if (words.argc!=2) { return fail(2,"usage: which NAME\n"); }
    const char* name=argument(1);
    const auto* entry=shell_command(name);
    if (const auto* alias=nick::active.find(name)) {
      put(alias->key); put("="); put(alias->value); put("\n");
    } else if (entry && entry->kind!=6) {
      put(name); put(entry->kind ? " (gcmd)\n" : " (builtin)\n");
    } else {
      // The system root is the only executable mount. Probe the resolved
      // file, never infer executability from a textual path prefix.
      FileStatV2 system{};
      if (FileGetStatV2(root,&system)<0) { return fail(1,"which: root unavailable\n"); }
      auto probe=[&](const char* candidate) -> int {
        int handle=Open(candidate,FS_READ);
        if (handle<0) { return handle; }
        FileStatV2 st{};
        int rc=FileGetStatV2(handle,&st);
        Close(handle);
        if (rc<0) { return rc; }
        if (st.mount_id!=system.mount_id) { return S_DENIED; }
        put(candidate); put("\n");
        return S_OK;
      };
      const char* p=name;
      while (*p && *p!='/') { ++p; }
      const char* image=expand_home(name);
      if (!image || (*p ? probe(image) : pathCandidates(name,probe))<0) {
        return fail(1,"which: not found\n");
      }
    }
    return flush()<0?1:0;
  }
  if (words.argc>(streq(command,"help")?2u:1u)) return fail(2,"usage error\n");
  if (streq(command,"aliases")) {
    nick::active.each([&](const nick::Entry& e) {
      put(e.key); put("="); put(e.value); put("\n");
    });
  } else if (streq(command,"colors")) {
    for (u32 i=0;i<shade::Count;++i) {
      put(shade::keys[i]); put("="); put(shade::names[palette.index[i]]); put("\n");
    }
    samples();
  } else if (streq(command,"pwd")) {
    put("/"); put(cwd); put("\n");
  } else if (streq(command,"help")) {
    if (words.argc==1) catalog();
    else {
      const auto* alias=nick::active.find(argument(1));
      if (alias) {
        put(alias->key); put("="); put(alias->value); put("\n");
      }
      const ShellCommand* item=shell_command(alias ? alias->command : argument(1));
      if (!item) return fail(1,"help: unavailable command\n");
      put(item->usage); put("\n"); put(item->details); put("\n");
      if (streq(item->name,"colors")) { samples(); }
    }
  } else if (streq(command,"history")) {
    for (u32 i=history_total-history_count;i!=history_total;++i) {
      integer((i32)(i+1)); put(" "); put(history[i%recall_store::Slots]); put("\n");
    }
  } else if (streq(command,"env")) {
    char** env=nullptr;
    if (ExportEnvironment(&env)) return fail(1,"env: not enough memory\n");
    for (u32 i=0;env[i] && !output.error;++i) { put(env[i]); put("\n"); }
    free(env);
  } else if (streq(command,"jobs")) {
    for (auto& j:jobs) if (j.group) job(j);
  } else {
    put("status code="); integer(last_code);
    put(" reason="); integer((i32)last_reason);
    put(" start="); integer(last_start);
    char time[21];
    put(" elapsed_us="); process_number(last_completion.elapsed_us,time); put(time);
    put(" user_us="); process_number(last_completion.user_us,time); put(time);
    put(" system_us="); process_number(last_completion.system_us,time); put(time);
    put("\n");
  }
  return flush()<0?1:0;
}
void ShellDisplay::samples() {
  put("Foreground 0-15, background 0-7:\n");
  for (u32 i=0;i<16;++i) {
    // Give swatches their own backing. Even the current background has a readable label.
    if (colorConsole && (output.handle==(int)cli.out || output.handle==(int)cli.err)) {
      if (flush()<0) { return; }
      output.error=paint(output.handle,"##",2,(u8)i,i<7?7:0);
      put(" ");
    }
    put(shade::names[i]);
    if (i%4==3) { put("\n"); }
    else {
      for (u32 n=strlen(shade::names[i]);n<14;++n) { put(" "); }
    }
  }
}
static void displayBuiltin(PipelineLaunch& build,const char* command) {
  ShellBindings streams;
  if (build.redirects) {
    const auto& cmd=*build.redirects;
    for (u32 i=cmd.first;i<cmd.end;++i) if (parsed.tokens[i].op==ShellOp::Input) {
      put("display builtins accept output redirection only\n");
      status(2,PROCESS_EXITED,0); return;
    }
    if (!streams.validate() || !streams.apply(cmd,build.dirty)) return;
  }
  ShellDisplay display(streams.out,streams.err);
  int rc=display.run(command);
  if (!rc && streq(command,"status")) execution.condition=0;
  else status(rc,PROCESS_EXITED,0);
}
static void killProcess() {
  if (usage(2,2)) return;
  u32 pid=0;
  for (const char* p=args[1];*p;++p) {
    const u32 digit=(u32)(*p-'0');
    if (digit>9 || pid>(0xffffffffu-digit)/10) { pid=0; break; }
    pid=pid*10+digit;
  }
  if (!pid) {
    put("usage: kill PID\n");
    status(2,PROCESS_EXITED,0);
    return;
  }
  // pvsh is neither its own parent nor the session manager. The kernel
  // checks the full PID and authority together, including self-denial.
  const int rc=ManageProcess(pid);
  if (rc==S_DENIED) put("kill: permission denied\n");
  else if (rc==S_NOTFOUND) put("kill: process not found\n");
  else if (rc!=S_OK) put("kill: cancel failed\n");
  status(rc==S_OK?0:1,PROCESS_EXITED,0);
}
static void stage(PipelineLaunch& build,bool pipeline,bool confirmed) {
  if (!words.argc) {
    if (build.redirects) {
      ShellBindings streams;
      if (streams.validate() && streams.apply(*build.redirects,build.dirty)) status(0,PROCESS_EXITED,0);
    }
    return;
  }
  const ShellCommand *entry = shell_command(words.bytes);
  const char *command = entry ? entry->name : words.bytes;
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
  if (batch && streq(command,"pavoshell")) {
    const char msg[]="Remote shell does not support pavoshell\n";
    StreamWriteAll(cli.err,msg,sizeof(msg)-1);
    status(2,PROCESS_EXITED,S_DENIED);
    return;
  }
  if(batch && (streq(command,"edit") || streq(command,"fg") || streq(command,"bg"))) {
    const char msg[]="Remote shell does not support edit, fg or bg\n";
    StreamWriteAll(cli.err,msg,sizeof(msg)-1);
    status(2,PROCESS_EXITED,S_DENIED);return;
  }
#endif
  if (entry && !entry->kind) {
    if (background || pipeline) {
      put("Shell builtins cannot run in pipelines or background\n"); status(2,PROCESS_EXITED,0); return;
    }
    if (displayCommand(command)) { displayBuiltin(build,command); return; }
    if (build.redirects) {
      put("Shell builtin redirection unavailable\n"); status(2,PROCESS_EXITED,0); return;
    }
  }
  if ((pipeline || build.redirects) && entry && streq(command,"echo")) {
    if (shell_echo(args+1,words.argc-1,nullptr,STARTUP_MAX)<0) {
      put("echo: unsupported escape\n"); status(2,PROCESS_EXITED,0); return;
    }
  }
  if (!entry || entry->kind==6) {
    static char image[SHELL_PATH_BYTES];
    const char* spelling=expand_home(command);
    if (!spelling || strlen(spelling)>=sizeof(image)) { start_error(S_NAMETOOLONG); return; }
    copy(image,spelling);
    const char* p=image;
    while (*p && *p!='/') ++p;
    build.launch(0,image,!*p);
    return;
  }
  args[0]=command;
  if (streq(command,"history")) {
    using recall_store::Mode;
    const char* action=words.argc==2 ? argument(1) : "";
    Mode mode;
    if (streq(action,"on")) { mode=Mode::Enable; }
    else if (streq(action,"off")) { mode=Mode::Disable; }
    else if (streq(action,"clear")) { mode=Mode::Clear; }
    else if (streq(action,"save")) { mode=Mode::Merge; }
    else { put("usage: history [on|off|clear|save]\n"); status(2,PROCESS_EXITED,0); return; }
    int rc=recall_store::sync(mode,pendingSave);
    if (rc<0) { put("history: "); put(StatusText(rc)); put("\n"); }
    if (pendingSave) {
      int saved=saveWorkspace();
      if (saved<0) { saveFailure(saved); rc=saved; }
    }
    status(rc<0?1:0,PROCESS_EXITED,0);
    return;
  }
  if (streq(command,"time")) { put("time must start a pipeline\n"); status(2,PROCESS_EXITED,0); return; }
  if (streq(command,"kill")) { killProcess(); return; }
  if (streq(command,"fg") || streq(command,"bg")) {
    resumeJob(streq(command,"fg")); return;
  }
  if (streq(command,"export") || streq(command,"unset")) {
    if (usage(2,2)) return;
    char* name=const_cast<char*>(args[1]);
    u32 n=0;
    while (shell_name_char(name[n],!n)) ++n;
    bool assign=streq(command,"export");
    if (!n || name[n]!=(assign?'=':0)) {
      put("invalid variable name or assignment\n"); status(2,PROCESS_EXITED,0); return;
    }
    name[n]=0;
    int result=assign ? setenv(name,name+n+1,1) : unsetenv(name);
    if (result) put("environment update failed\n");
    status(result?1:0,PROCESS_EXITED,0);
    return;
  }
  if (streq(command, "exit")) {
    if (usage(1, 2))
      return;
    i32 code = last_code;
    if (words.argc == 2 &&
        (shell_integer(args[1], &code) || code < 0 ||
         code > 255)) {
      put("exit expects 0..255\n");
      status(2, PROCESS_EXITED, 0);
      return;
    }
    requestExit(code,confirmed);
    return;
  }
  if (const auto* domain=settings::find(command)) {
    status(settings::update(*domain,words.argc==2?argument(1):""),PROCESS_EXITED,0);
    return;
  }
  if (streq(command,"clear") || streq(command,"pavoshell")) {
    if (usage(1,1)) { return; }
    const int rc=streq(command,"clear") ? clear_display() : welcome(Welcome::Redisplay);
    status(rc<0 ? 1 : 0,PROCESS_EXITED,rc<0 ? rc : 0);
    return;
  }
  if (streq(command, "cd")) {
    if (usage(1, 2))
      return;
    const char* target=expand_home(words.argc==1?"~":argument(1));
    if (!target) { start_error(S_NAMETOOLONG); return; }
    if (streq(target,"-")) {
      static char previous[SHELL_PATH_BYTES];
      previous[0]='/'; copy(previous+1,filesystem.previous_cwd());
      target=previous;
    }
    int result=Chdir(target);
    if(result<0){put("cd failed ");integer(result);put("\n");status(1,PROCESS_EXITED,0);return;}
    if (GetCwd(cwd,sizeof(cwd)) < 0) Exit(1);
    if (setenv("PWD",cwd,1)) Exit(1);
    filesystem.sync_cwd(cwd);
    copy(cwd,filesystem.cwd());
  } else if (entry && entry->kind == 1) {
    build.launch(0);
    return;
  } else if (entry && entry->kind == 5) {
    if (!writable_session())
      return;
    using path_args::Kind;
    const Kind op=path_args::kind(command);
    path_args::Options options{};
    if (op==Kind::Other ? words.argc!=3 : !path_args::parse(op,words.argc,args,options)) {
      put("usage: "); put(entry->usage); put("\n");
      status(2,PROCESS_EXITED,0);
      return;
    }
    if (op!=Kind::Other) {
      // Pass the grant-relative cwd once. The worker checks each original
      // operand separately, including malformed paths between valid ones.
      for (u32 i=words.argc;i>1;--i) args[i+1]=args[i-1];
      args[1]="--cwd";
      args[2]=cwd;
      words.argc+=2;
      u32 rights=FS_LOOKUP;
      if (options.recursive) { rights|=FS_READ|FS_ENUM; build.recursive=true; }
      if (op==Kind::Copy) { rights|=FS_READ|FS_WRITE|FS_CREATE; }
      else if (op==Kind::Touch) rights|=FS_WRITE|FS_CREATE;
      else if (op==Kind::Mkdir) rights|=FS_CREATE;
      else rights|=FS_REMOVE;
      build.launch(rights);
      return;
    }
    static char paths[2][SHELL_PATH_BYTES];
    for (u32 i=1;i<3;++i) {
      if (shell_path(args[i],paths[i-1])) {
        put("path outside grant or too long\n");
        status(1,PROCESS_EXITED,0);
        return;
      }
      args[i]=paths[i-1];
    }
    build.launch(FS_LOOKUP | FS_CREATE | FS_REMOVE);
    return;
  } else if (entry && entry->kind == 2 && !streq(command,"ls") && !streq(command,"find") && !streq(command,"du")) {
    filter_args::Inputs inputs{};
    if (!filter_args::parse(words.argc,args,inputs)) {
      put("usage: "); put(entry->usage); put("\n");
      status(2,PROCESS_EXITED,0);
      return;
    }
    // Expansion and redirect targets are still live until launch returns.
    // Pack only the rewritten paths, not a 4 KiB slot for every word.
    static char paths[STARTUP_MAX], path[SHELL_PATH_BYTES];
    u32 used=0;
    if (inputs.recursive && inputs.first==inputs.end) {
      args[words.argc++]=".";
      ++inputs.end;
      inputs.files=true;
    }
    for (u32 i=inputs.first;i<inputs.end;++i) {
      if (filter_args::stdinOperand(args[i])) continue;
      if (shell_path(args[i],path)) {
        put("path outside grant or too long\n");
        status(1,PROCESS_EXITED,0);
        return;
      }
      // A root-relative spelling of /- must not turn into stdin or an option.
      const u32 prefix=path[0]=='-' ? 2 : 0;
      const u32 bytes=strlen(path)+1;
      if (prefix+bytes>sizeof(paths)-used || prefix+bytes>SHELL_PATH_BYTES) {
        put("argument limit\n"); status(2,PROCESS_EXITED,0); return;
      }
      args[i]=paths+used;
      if (prefix) { paths[used++]='.'; paths[used++]='/'; }
      memcpy(paths+used,path,bytes);
      used+=bytes;
    }
    if (inputs.command==filter_args::Kind::Tee) {
      // Even a read-only session must be able to forward stdin to stdout.
      u32 rights=FS_LOOKUP | FS_READ;
      if (writable) rights |= FS_WRITE | FS_CREATE | FS_COMMIT;
      build.launch(rights,nullptr,false,true);
    } else { build.launch(inputs.hasFiles() ? FS_READ | FS_LOOKUP | (inputs.recursive ? FS_ENUM : 0) : 0); }
    return;
  } else if (entry && entry->kind == 2) {
    listing::Options options;
    finding::Options find;
    disk_usage::Options du;
    if (!(streq(command,"du") ? disk_usage::parse(words.argc,args,du) :
          streq(command,"ls") ? listing::parse(words.argc,args,options)
                                : finding::parse(words.argc,args,find))) {
      put("usage: "); put(entry->usage); put("\n");
      status(2,PROCESS_EXITED,0);
      return;
    }
    if (streq(command,"find") && path_prefix(find.path,"~")) {
      const u32 index=streq(args[1],"--") ? 2 : 1;
      args[index]=expand_home(find.path);
      if (!args[index]) { start_error(S_NAMETOOLONG); return; }
    }
    for (u32 i=words.argc;i>1;--i) { args[i+1]=args[i-1]; }
    args[1]="--cwd";
    args[2]=cwd;
    words.argc+=2;
    build.launch(FS_READ | FS_LOOKUP | FS_ENUM);
    return;
  } else {
    put("unknown command: ");
    put(command);
    put("\n");
    status(127, PROCESS_EXITED, 0);
    return;
  }
  status(0, PROCESS_EXITED, 0);
}
static void launchPipeline(const ShellPipeline& plan,bool confirmed,globbing::Snapshot* stages) {
  background=plan.next==ShellOp::Background;
  PipelineLaunch build{};
  build.plan = &plan;
  auto prepare=[&](u32 i) {
    const auto& cmd=parsed.stages[plan.first+i];
    build.redirects=cmd.end-cmd.first==cmd.argc?nullptr:&cmd;
    build.needsInput=i!=0;
    stages[i].select();
  };
  // Check rewritten startup vectors and rights before reserving a job.
  if (plan.count>1) {
    bool display = false;
    build.checking=true;
    for (u32 i=0;i<plan.count;++i) {
      prepare(i);
      const auto* entry=shell_command(words.bytes);
      if (entry && !entry->kind) {
        if (!i && !background && !build.redirects && displayCommand(entry->name)) { display = true; continue; }
        put("Shell builtins cannot run in pipelines\n"); status(2,PROCESS_EXITED,0); return;
      }
      build.valid=false;
      stage(build,true,confirmed);
      if (!build.valid) return;
    }
    build.checking=false;
    if (interrupted()) return;
    // A display builtin can supply the first pipe without a child.
    const u32 children = plan.count - (display ? 1u : 0u);
    SystemInfo info{};
    if (QuerySystemInfo(&info) < 0 || children >= info.max_processes ||
        children > PROCESS_COMPLETIONS || plan.count - 1 > PIPE_COUNT) {
      put("pipeline exceeds system capacity\n");
      status(2,PROCESS_EXITED,S_LIMIT);
      return;
    }
  }
#ifdef PAVONIS_SHELL_BRIDGE
  SlotProbe pressure;
  if (streq(shellMode,"shell-chain-test") && plan.count>1) {
    peakHandles=probeIssues=0;
    sampleSlots();
    if (getenv("MEASURE_SLOTS")) { put("handles before "); integer(peakHandles); put("\n"); }
    if (getenv("FILL_SLOTS")) { pressure.fill(); pressure.release(4); }
  }
#endif
  for (u32 i=plan.count;i--;) {
    prepare(i);
    if (!i && plan.count>1 && displayCommand(words.bytes)) {
      // No reader runs until ContinueJob. A full pipe must never block pvsh.
      ShellDisplay display(build.writer,cli.err,true);
      display.run(words.bytes);
      Close(build.writer);
      build.writer=0;
      if (display.output.error && display.output.error!=S_CLOSED) {
        build.rollback();
        put("builtin pipeline: "); put(StatusText(display.output.error)); put("\n");
        status(1,PROCESS_EXITED,0);
        return;
      }
      // The last stage determines pipeline status.
      break;
    }
    stage(build,plan.count>1,confirmed);
    if (build.deferredError || build.count!=plan.count-i) { build.rollback(); return; }
  }
#ifdef PAVONIS_SHELL_BRIDGE
  if (streq(shellMode,"shell-chain-test") && peakHandles) {
    put("handles peak "); integer(peakHandles); put("\n");
    put("handles capacity "); integer(probeCapacity); put("\n");
    put("probe issues "); integer(probeIssues); put("\n");
  }
#endif
  build.start(plan);
}
static void runPipeline(const ShellPipeline& plan,bool confirmed) {
  auto* stages=static_cast<globbing::Snapshot*>(calloc(plan.count,sizeof(globbing::Snapshot)));
  if (!stages) { start_error(S_NOMEM); return; }
  const i32 previous=last_code;
  u32 i=0;
  for (;i<plan.count;++i) {
    if (!stages[i].capture(parsed.stages[plan.first+i],previous)) { break; }
  }
  if (i==plan.count && !interrupted()) { launchPipeline(plan,confirmed,stages); }
  while (i) { free(stages[--i].data); }
  free(stages);
}
static void executePipeline(const ShellPipeline& plan,bool confirmed) {
  auto& first=parsed.stages[plan.first];
  const auto& token=parsed.tokens[first.first];
  if (token.op!=ShellOp::Word || token.end-token.begin!=4 || line[token.begin]!='t' || line[token.begin+1]!='i' ||
      line[token.begin+2]!='m' || line[token.begin+3]!='e') {
    runPipeline(plan,confirmed);
    return;
  }
  if (first.argc<2 || plan.next==ShellOp::Background) {
    put("usage: time PIPELINE\n"); status(2,PROCESS_EXITED,0); return;
  }
  SystemSnapshot before{},after{};
  const bool clock=QuerySystemSnapshot(&before)==S_OK && before.ticks_hz;
  ++first.first; --first.argc;
  runPipeline(plan,confirmed);
  --first.first; ++first.argc;
  char result[64]="time: unavailable\n";
  if (clock && QuerySystemSnapshot(&after)==S_OK && after.ticks>=before.ticks && after.ticks_hz==before.ticks_hz) {
    u32 rest=0;
    copy(result,"real ");
    process_number(clock_text::divide(after.ticks-before.ticks,before.ticks_hz,rest),result+5);
    char* p=result+strlen(result);
    *p++='.';
    const u32 ms=(u32)clock_text::divide((u64)rest*1000,before.ticks_hz,rest);
    *p++=(char)('0'+ms/100);
    clock_text::pair(p,ms%100);
    copy(p+2,"s\n");
  }
  StreamWriteAll(cli.err,result,strlen(result));
}
static void executeLine(void) {
  struct Diagnostics {
    Diagnostics() { messageRole=shade::Error; }
    ~Diagnostics() { messageRole=shade::Text; }
  } diagnostics;
  if (!length)
    return;
  // A repeated save/exit after a failed commit should only retry the
  // volume commit, without manufacturing another history publication.
  if (!pendingSave || (!streq(line,"history save") && !streq(line,"exit"))) {
    recall_store::remember(line,true);
  }
  pollJobs();
  const bool confirmed=exitWarning;
  if (!confirmed) exitSaveFailed=false;
  exitWarning=false;
  if (!shell_plan(line,length,parsed)) {
    put("syntax error");
    put(" at byte "); integer(parsed.error+1); put("\n");
    status(2,PROCESS_EXITED,0); return;
  }
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
  if(batch) for(u32 i=0;i<parsed.count;i++) if(parsed.pipes[i].next==ShellOp::Background) {
    const char msg[]="Remote shell does not support background jobs (&)\n";
    StreamWriteAll(cli.err,msg,sizeof(msg)-1);
    status(2,PROCESS_EXITED,S_INVALID);return;
  }
#endif
  // Only an executed pipeline changes the condition. A skipped pipeline
  // still contributes its connector to the next left-associative decision.
  for (u32 i=0;i<parsed.count;++i) {
    ShellOp link=i?parsed.pipes[i-1].next:ShellOp::Sequence;
    if ((link==ShellOp::And && execution.condition!=0) ||
        (link==ShellOp::Or && execution.condition==0)) continue;
    if (i) pollJobs();
    if (interrupted()) return;
    executePipeline(parsed.pipes[i],i==0 && confirmed);
    if (execution.stop) return;
  }
}
static void execute() {
  execution={};
  if (interrupted()) return;
  executeLine();
  if (!execution.stop) interrupted();
}
static int starts(const char *s, const char *prefix) {
  while (*prefix)
    if (*s++ != *prefix++)
      return 0;
  return 1;
}
static void complete_input(void) {
  static pavonis::shell_completion::Word word;
  if(pavonis::shell_completion::locate(line,length,editor.cursor,word)<0){return;}
  if (word.mkdirOption && (streq(word.prefix,"-") || streq(word.prefix,"-p"))) {
    if (pavonis::fs_client::replace_word(line,sizeof(editor.text),length,editor.cursor,
                                      word.begin,word.end,"-p",true)==S_OK) render_edit();
    return;
  }
  bool commandWord=word.command;
  for(const char* p=word.prefix;*p;++p) if (*p=='/') commandWord=false;
  if(commandWord){
    // Catalog and alias names live through completion. Directory entries
    // borrow the scan buffer and need their own storage.
    const char* choices[128];
    static char images[128][256],dir[SHELL_PATH_BYTES];
    u32 matches=0;
    bool more=false;
    auto add=[&](const char* name,bool image=false){
      if(!starts(name,word.prefix)) return;
      for(u32 i=0;i<matches;++i) if(streq(choices[i],name)) return;
      if(matches==128){ more=true; return; }
      if (image) {
        copy(images[matches],name);
        name=images[matches];
      }
      choices[matches++]=name;
    };
    for(const auto& command:shell_commands) add(command.name);
    nick::active.each([&](const nick::Entry& e) { add(e.key); });
    const char* path=getenv("PATH");
    for(u32 dirs=0;path && *path && !more;) {
      const char* start=path;
      while(*path && *path!=':') ++path;
      u32 bytes=path-start;
      if (*path) ++path;
      if (!bytes || bytes>=sizeof(dir)) continue;
      if (++dirs>32) { more=true; break; }
      memcpy(dir,start,bytes); dir[bytes]=0;
      u32 before=matches;
      int rc=filesystem.scan(files,dir,[&](int,const pavonis::directory_v2::EntryView& e){
        if(e.kind==DirectoryKindV2::Regular && e.name_bytes>5 && streq(e.name+e.name_bytes-5,".xqtb")) {
          // Only emit unescaped command names accepted by the application builder.
          for(u32 i=0;i<e.name_bytes-5u;++i) {
            char c=e.name[i];
            if(!(c>='a'&&c<='z') && !(c>='0'&&c<='9') && c!='-' && c!='_') return S_OK;
          }
          if (!streq(e.name,"edit.xqtb")) { add(e.name,true); }
        }
        return S_OK;
      });
      if(rc<0) matches=before;
    }
    if(!matches) return;
    char common[SHELL_LINE]; copy(common,choices[0]);
    for(u32 i=1;i<matches;++i){
      u32 j=0; while(common[j]&&common[j]==choices[i][j]) ++j;
      common[j]=0;
    }
    if(more || (matches>1&&strlen(common)==strlen(word.prefix))){
      render_edit(EditAction::Commit);
      for(u32 i=0;i<matches;++i){put(choices[i]);put("\n");}
      if(more) put("... more matches\n");
    }else if(pavonis::fs_client::replace_word(line,sizeof(editor.text),length,editor.cursor,word.begin,word.end,common,matches==1)<0){return;}
  }else{
    static char parent[FILE_V2_PATH_BYTES],spelling[FILE_V2_PATH_BYTES];
    copy(spelling,word.prefix);u32 prefix=0;
    for(u32 i=0;spelling[i];++i){if(spelling[i]=='/'){prefix=i+1;}}
    memcpy(parent,spelling,prefix);parent[prefix]=0;
    const char* search=expand_home(prefix?parent:".");
    if (!search) return;
    pavonis::fs_client::Completion result;
    if(filesystem.complete(files,search,word.prefix+prefix,result)<0||!result.matches){return;}
    if(strlen(result.common)>strlen(word.prefix+prefix)||result.matches==1){
      spelling[prefix]=0;
      if(filesystem.apply_completion(line,sizeof(editor.text),length,editor.cursor,word.begin,word.end,spelling)<0){return;}
    }else{
      render_edit(EditAction::Commit);
      for(u32 i=0;i<result.stored;++i){const auto* candidate=filesystem.candidate(i);char escaped[1021];
        pavonis::directory_v2::EntryView entry{};entry.name=candidate->name;entry.name_bytes=candidate->bytes;
        if(pavonis::fs_client::display_name(entry,escaped,sizeof(escaped))==S_OK){put(escaped);put("\n");}}
      if(result.more){put("... more matches\n");}
    }
  }
  render_edit();
}
static void edit_key(int key) {
  if (key == 328) {
    if (recall < 0)
      copy(draft, line);
    if ((u32)(recall + 1) < history_count)
      recall++;
    if (recall >= 0)
      line_set(&editor, history[(history_total - 1 - (u32)recall) % recall_store::Slots]);
  } else if (key == 336) {
    if (recall >= 0) {
      recall--;
      line_set(&editor, recall < 0
                            ? draft
                            : history[(history_total - 1 - (u32)recall) % recall_store::Slots]);
    }
  } else if (key == 12) {
    const int rc=clear_display(ClearContent::Input);
    if (rc<0) { edit_failure("SHELL CLEAR ",rc); }
    return;
  } else if (key == 9) {
    complete_input();
    return;
  } else
    line_key(&editor, key);
  render_edit();
}
int main(int argc,char** argv) {
  const auto* startup=StartupVector();
  if (startup) {
    cli.in=startup->in; cli.out=startup->out; cli.err=startup->err;
  }
  StartInfo start;
  terminal = TerminalCurrent();
  root = StartDirectory();
  if (QueryStartInfo(&start) || start.policy != PROCESS_STRICT || start.caps ||
      (!startup && QueryCliInfo(&cli)) || terminal < 0 || root < 0) {
    Log("pvsh requires an interactive session\n");
    return 2;
  }
  pavonis::fs_client::Memory memory{nullptr,
    [](void*,u32 bytes)->void*{u32 p=AnonMap(bytes);return AnonMapStatus(p)==S_OK?(void*)p:nullptr;},
    [](void*,void* p){AnonUnmap(p);}};
  if(filesystem.initialize(root,memory)<0 || Chdir("/home/user")<0 || GetCwd(cwd,sizeof(cwd))<0){return 1;}
  // Lazy decode, provenance and match storage for argv and redirects,
  // then a pointer table. Each argument needs at least a NUL and a pointer.
  expanded=(char*)AnonMap(6*STARTUP_MAX+(STARTUP_MAX/5+3)*sizeof(*args));
  if (AnonMapStatus((u32)expanded) || setenv("HOME","/home/user",0) ||
      setenv("PATH","/boot:/apps",0) || setenv("PWD",cwd,1)) return 1;
  args=reinterpret_cast<const char**>(expanded+6*STARTUP_MAX);
  filesystem.sync_cwd(cwd);
  copy(cwd,filesystem.cwd());
  u32 historyAddress=AnonMap(recall_store::Slots*SHELL_LINE);
  if(AnonMapStatus(historyAddress)!=S_OK){filesystem.release();return 1;}
  history=(char (*)[SHELL_LINE])historyAddress;
  shellMode=startup ? (argc==1?argv[0]:"") : (cli.argc==1?cli.bytes:"");
  colorConsole=streq(shellMode,"shell-write-color");
  writable = colorConsole || streq(shellMode,"shell-write");
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
  batch=startup && argc==2 && streq(argv[0],"remote-once");
  if(batch) writable=true;
#endif
  FileStatV2 workspace{};
#ifdef PAVONIS_SHELL_BRIDGE
  writable = writable || streq(shellMode, "shell-commit-test") || streq(shellMode,"shell-chain-test");
#endif
  homeDirectory=Open("/home/user",FS_LOOKUP | (writable ? FS_COMMIT : 0),OPEN_DIRECTORY);
  if(homeDirectory<0 || FileGetStatV2(homeDirectory,&workspace)<0){return 1;}

  writable=writable&&!workspace.readonly;
#ifndef PAVONIS_SHELL_BRIDGE
  recall_store::local=colorConsole;
  if (recall_store::local && recall_store::sync(recall_store::Mode::Load,pendingSave)<0) {
    put("history: could not load ~/.pvsh_history\n");
  }
#endif
  for (const auto& domain:settings::domains) {
    if (colorConsole || streq(domain.name,"colors")) { settings::update(domain,"reload",true); }
  }
#if PAVONIS_REMOTE || defined(PAVONIS_SHELL_BRIDGE)
  if(batch) {
    length=strlen(argv[1]);
    if(!length || length>=sizeof(line)) return 2;
    memcpy(line,argv[1],length+1);
    execute();
    return last_code;
  }
#endif
  if (welcome(Welcome::Startup)<0) { return 1; }
  prompt();
  char utf[4];
  u32 utf_used = 0, utf_need = 0;
  auto endInput = [&]() {
    render_edit(EditAction::Commit);
    if (length && !rejected) {
      execute();
      // An explicit exit in the final line may already have warned.
      if (!exitWarning) requestExit(last_code,false);
    } else requestExit(last_code,exitWarning);
    line_set(&editor, "");
    recall=-1; rejected=0; utf_used=utf_need=0;
    prompt();
  };
  for (;;) {
    pollJobs();
    TerminalEvent event;
    if (TerminalNextEvent(terminal, &event) == 0) {
      if (event.type == TERM_TEXT) {
        input[0] = (char)event.value;
        position = 0;
        available = 1;
        goto consume;
      }
      if (event.type == TERM_EOF) {
        endInput();
        continue;
      }
      if (event.type == TERM_KEY && event.value == 3) {
        render_edit(EditAction::Commit);
        line_set(&editor, "");
        position = available;
        recall = -1;
        draft[0] = 0;
        utf_used = utf_need = 0;
        rejected = 0;
        exitWarning=false;
        status(130, PROCESS_CANCELED, 0);
        prompt();
      } else if (event.type == TERM_KEY) {
        utf_used = utf_need = 0;
        edit_key((int)event.value);
      } else if (event.type == TERM_RESIZE)
        render_edit();
      continue;
    }
    if (position == available) {
      int n = StreamRead(cli.in, input, sizeof(input));
      if (n == S_AGAIN) {
        int ready = TerminalWaitInput(terminal, 0, hasJobs() ? TERM_WAIT_JOBS : 0);
        if (ready == S_CLOSED) {
          return last_code;
        }
        if (ready < 0) {
          return 1;
        }
        continue;
      }
      if (n == 0) {
        endInput();
        continue;
      }
      if (n == S_CLOSED)
        return last_code;
      if (n < 0)
        return 1;
      position = 0;
      available = (u32)n;
    }
  consume:;
    u8 c = (u8)input[position++];
    if (c == '\n') {
      utf_used = utf_need = 0;
      if (!rejected) {
        render_edit(EditAction::Commit);
        execute();
      }
      line_set(&editor, "");
      recall = -1;
      rejected = 0;
      prompt();
      continue;
    }
    if (rejected)
      continue;
    if (c == 8 || c == 9) {
      utf_used = utf_need = 0;
      edit_key(c);
      continue;
    }
    int result = 0;
    if (c < 128) {
      utf_used = utf_need = 0;
      char ch = (char)c;
      result = line_insert(&editor, &ch, 1);
    } else {
      if (!utf_used)
        utf_need=text_cell::bytes(c) ? text_cell::bytes(c) : 1;
      utf[utf_used++] = (char)c;
      if (utf_used == utf_need) {
        result = line_insert(&editor, utf, utf_used);
        utf_used = utf_need = 0;
      }
    }
    if (result < 0) {
      render_edit(EditAction::Commit);
      put("input rejected: invalid UTF-8 or line limit\n");
      line_set(&editor, "");
      rejected = 1;
    }
    render_edit();
  }
}
