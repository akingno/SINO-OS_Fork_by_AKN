#include "process_info.h"
#include "sdk.h"
#include "stream.h"
#include "gsh_parse.h"
#include "shell_commands.h"
#include "shell_banner.h"
#include "line_edit.h"
#include "fs_client.h"
#include "shell_completion.h"
#define SHELL_PATH_BYTES FILE_V2_PATH_BYTES
static sino::fs_client::Session filesystem;
static sino::file_v2::NativeTransport transport;
static sino::file_v2::Client<sino::file_v2::NativeTransport> files(transport);
static int raw_path(const char* base,const char* input,char* out) {return sino::fs_client::join_path(base,input,out,SHELL_PATH_BYTES);}
static CliInfo cli;
static ShellWords words;
static const char* args[SHELL_WORDS];
static char* expanded;
static int terminal, root, writable;
static const char* shellMode;
static char cwd[SHELL_PATH_BYTES];
static char (*history)[SHELL_LINE];
static u32 history_total, history_count;
static i32 last_code, last_start;
static u32 last_reason = PROCESS_EXITED;
static char input[64];
static u32 position, available;
static LineEditor editor;
#define line editor.text
#define length editor.length
static int clear_next, recall = -1, rejected;
static char draft[SHELL_LINE];
static void put(const char *text) {
  u32 left=strlen(text);
  while (left) {
    u32 written=0;
    if (StreamWriteAllFor(cli.out,text,left>RUN_IO_MAX?RUN_IO_MAX:left,300,&written)<0 || !written) Exit(1);
    text+=written; left-=written;
  }
}
static void integer(i32 value) {
  u32 magnitude = (u32)value;
  if (value < 0) {
    put("-");
    magnitude = 0u - magnitude;
  }
  char text[12];
  number(magnitude, text);
  put(text);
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
static void render_edit(u32 action) {
  static TerminalEdit frame;
  memset(&frame, 0, sizeof(frame));
  copy(frame.text, "gsh:/");
  const char* display=cwd;u32 bytes=strlen(cwd);
  if(bytes>80){display+=bytes-80;while(((u8)*display&0xc0)==0x80){++display;}copy(frame.text+strlen(frame.text),"...");}
  copy(frame.text + strlen(frame.text), display);
  copy(frame.text + strlen(frame.text), " $ ");
  u32 prefix = strlen(frame.text);
  copy(frame.text + prefix, line);
  frame.bytes = prefix + length;
  frame.cursor = prefix + editor.cursor;
  frame.action = action;
  int s = TerminalEditSend(terminal, &frame);
  if (s < 0)
    edit_failure("SHELL EDIT SEND ", s);
  s = TerminalEditWait(terminal);
  if (s < 0)
    edit_failure("SHELL EDIT ACK ", s);
}
static void prompt(void) {
  int mode = TerminalMode(terminal, 0);
  if (mode < 0)
    edit_failure("SHELL RAW MODE ", mode);
  render_edit(clear_next ? 2 : 0);
  clear_next = 0;
}
static ProcessCompletion last_completion;
static void status(i32 code, u32 reason, i32 startup) {
  last_completion = {};
  last_code = code;
  last_reason = reason;
  last_start = startup;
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
  put("\n");
  status(error == S_NOTFOUND ? 127 : 126, 0, error);
}
// The executable handle fixes the search root. PATH never selects a grant.
static int searchPath(ProcessCreateSpec& spec,u32& pid) {
  const char* name=args[0];
  if (!*name) return S_NOTFOUND;
  for (const char* p=name;*p;++p) if (*p=='/') return S_DENIED;
  const char* path=getenv("PATH");
  bool denied=false;
  while (path && *path) {
    const char* dir=path;
    while (*path && *path!=':') ++path;
    u32 len=path-dir;
    if (*path) ++path;
    if (!len) continue;
    if (len<5 || dir[0]!='/' || dir[1]!='b' || dir[2]!='o' || dir[3]!='o' ||
        dir[4]!='t' || (len>5 && dir[5]!='/')) { denied=true; continue; }
    while (len>5 && dir[len-1]=='/') --len;
    static char relative[SHELL_PATH_BYTES];
    u32 prefix=len>5 ? len-6 : 0;
    if (prefix+strlen(name)+2>sizeof(relative)) return S_LIMIT;
    if (prefix) {
      if (dir[6]=='/') { denied=true; continue; }
      memcpy(relative,dir+6,prefix);
      relative[prefix++]='/';
    }
    copy(relative+prefix,name);
    spec.path=(u32)relative;
    int h=CreateProcessVector(&spec,&pid,words.argc,args);
    if (h!=S_NOTFOUND) return h;
  }
  return denied ? S_DENIED : S_NOTFOUND;
}
static void external(u32 rights, bool boot = false, const char* image = nullptr, bool search=false) {
  ProcessCreateSpec spec{};
  spec.size = sizeof(spec);
  spec.version = 1;
  spec.policy = PROCESS_STRICT;
  spec.job = PROCESS_NEW_JOB;
  spec.image_directory = StartBootDirectory();
  spec.path = (u32)(image ? image : "gcmd.snx");
  spec.in = cli.in;
  spec.out = cli.out;
  spec.err = cli.err;
  if (rights) {
    spec.directory = root;
    spec.directory_rights = rights;
  }
  if (boot) {
    spec.boot_directory = spec.image_directory;
    spec.boot_rights = FS_LOOKUP | FS_READ;
    if (streq(args[0], "ls-boot")) spec.boot_rights |= FS_ENUM;
  }
  u32 pid=0;
  if (image) spec.startup_flags=INHERIT_FS;
  int handle=search ? searchPath(spec,pid) : CreateProcessVector(&spec,&pid,words.argc,args);
  if (search && handle==S_NOTFOUND) {
    put("unknown command: "); put(image); put("\n"); status(127,PROCESS_EXITED,handle); return;
  }
  if (handle < 0) { start_error(handle); return; }
  position = available;
  const int started = ContinueJob(pid, PROCESS_FOREGROUND);
  // This single-threaded shell is the sole starter. BUSY may mean already running.
  if (started < 0 && started != S_BUSY && started != S_CLOSED) ManageProcess(pid);
  ProcessCompletion result{};
  int waited = WaitJob(handle, &result, 0);
  Close(handle);
  if (waited < 0) Exit(1);
  if (started < 0 && started != S_BUSY && started != S_CLOSED) { start_error(started); return; }
  u32 reason = result.reason;
  i32 code = result.code;
  if (reason != PROCESS_EXITED) {
    code = reason == PROCESS_CANCELED  ? 130
           : reason == PROCESS_FAULTED ? 128 + (i32)result.vector
                                       : 137;
    if (result.detail == PROCESS_DETAIL_OOM) { put("stopped: not enough memory\n"); }
    else { put("task ended reason="); integer((i32)reason); put("\n"); }
  }
  /* Keep write workers minimally authorized. The Shell owns COMMIT and must
   * flush successful mutations before publishing its next prompt. */
  if (writable && reason == PROCESS_EXITED && !code &&
      (rights & (FS_WRITE | FS_CREATE | FS_REMOVE))) {
#ifdef SINO_SHELL_BRIDGE
    if (streq(shellMode, "shell-commit-test")) { Log("EXT2 COMMIT ARM\n"); Yield(100); }
#endif
    CommitInfoV2 saved;
    int save = DirectoryCommitV2(root, &saved);
    if (save < 0) {
      put("save failed "); integer(save);
      put("; published changes are not confirmed durable\n");
      code = 1;
    }
  }
  status(code, reason, 0);
  last_completion = result;
}
static int path_prefix(const char *path, const char *prefix) {
  while (*prefix)
    if (*path++ != *prefix++)
      return 0;
  return !*path || *path == '/';
}
static int home_path(const char *path, char out[SHELL_PATH_BYTES]) {
  if (path_prefix(path, "/home/user"))
    path = path[10] ? path + 10 : "/";
  else if (path_prefix(path, "~"))
    path = path[1] ? path + 1 : "/";
  else if (path_prefix(path, "/boot"))
    return -1;
  return raw_path(cwd, path, out);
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
static void redirect_echo(u32 op_pos) {
  int append = line[op_pos + 1] == '>';
  u32 start = op_pos + 1 + (u32)append;
  static ShellWords target;
  static char path[SHELL_PATH_BYTES];
  if (!words.argc || !streq(argument(0), "echo") || words.argc==SHELL_WORDS ||
      shell_parse(line+start,length-start,&target,expanded+STARTUP_MAX,STARTUP_MAX,getenv) || target.argc!=1) {
    put("syntax error: expected echo text > path or echo text >> path\n");
    status(2, PROCESS_EXITED, 0);
    return;
  }
  if (!writable_session())
    return;
  if (home_path(target.bytes, path) || !*path) {
    put("path outside grant or invalid output file\n");
    status(1, PROCESS_EXITED, 0);
    return;
  }
  for (u32 i=words.argc;i>1;--i) args[i]=args[i-1];
  args[0]=append?"echo>>":"echo>";
  args[1]=path;
  words.argc++;
  external(FS_LOOKUP | FS_READ | FS_WRITE | FS_CREATE);
}
static void help_catalog(void) {
  put("Commands: help NAME for purpose, parameters and options.\n");
  const u32 kinds[] = {0, 1, 2, 5};
  const char *labels[] = {"Shell", "Text/system", "Read files",
      "Workspace (write session)"};
  for (u32 group = 0; group < sizeof(kinds) / sizeof(*kinds); group++) {
    put(labels[group]);
    put(":\n  ");
    u32 columns = 2;
    for (u32 i = 0; i < sizeof(shell_commands) / sizeof(*shell_commands); i++) {
      const ShellCommand *item = shell_commands + i;
      if (item->kind != kinds[group]) continue;
      u32 count = strlen(item->name);
      if (columns + count + 1 > 76) { put("\n  "); columns = 2; }
      put(item->name); put(" "); columns += count + 1;
    }
    put("\n");
  }
  put("echo text > path / >> path: replace / append to a file.\n");
  put("Aliases: DIR/dir/LS=ls TYPE/type/CAT=cat VER=ver cls=clear\n");
  put("         md=mkdir del=rm copy=cp ren=mv; / = /home/user\n");
  put("Scroll history: Shift+PageUp / Shift+PageDown.\n");
}
static void execute(void) {
  if (!length)
    return;
  if (history_total == 0xffffffffu)
    history_total = history_count;
  copy(history[history_total % 16], line);
  history_total++;
  if (history_count < 16)
    history_count++;
  u32 output_operator = shell_output_operator(line, length);
  int parsed=shell_parse(line,output_operator,&words,expanded,STARTUP_MAX,getenv);
  if (parsed) {
    put(parsed==-2?"argument limit\n":"syntax error\n");
    status(2,PROCESS_EXITED,0);
    return;
  }
  for (u32 i=0;i<words.argc;++i) args[i]=words.bytes+words.offsets[i];
  if (output_operator < length) {
    redirect_echo(output_operator);
    return;
  }
  if (!words.argc)
    return;
  const ShellCommand *entry = shell_command(words.bytes + words.offsets[0]);
  const char *command = entry ? entry->name : words.bytes + words.offsets[0];
  if (!entry && path_prefix(command, "/boot")) {
    if (!command[5] || !command[6] || command[6] == '/') start_error(S_DENIED);
    else external(0, false, command + 6);
    return;
  }
  if (!entry && command[0] == '/') { start_error(S_DENIED); return; }
  if (!entry) { external(0,false,command,true); return; }
  args[0]=command;
  if (streq(command,"env")) {
    if (usage(1,1)) return;
    char** env=nullptr;
    if (ExportEnvironment(&env)) { start_error(S_NOMEM); return; }
    for (u32 i=0;env[i];++i) { put(env[i]); put("\n"); }
    free(env);
    status(0,PROCESS_EXITED,0);
    return;
  }
  if (streq(command,"export") || streq(command,"unset")) {
    if (usage(2,2)) return;
    char* name=words.bytes+words.offsets[1];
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
  if (streq(command, "status")) {
    if (usage(1, 1))
      return;
    put("status code=");
    integer(last_code);
    put(" reason=");
    integer((i32)last_reason);
    put(" start=");
    integer(last_start);
    char time[21];
    put(" elapsed_us="); process_number(last_completion.elapsed_us, time); put(time);
    put(" user_us="); process_number(last_completion.user_us, time); put(time);
    put(" system_us="); process_number(last_completion.system_us, time); put(time);
    put("\n");
    return;
  }
  if (streq(command, "exit")) {
    if (usage(1, 2))
      return;
    i32 code = last_code;
    if (words.argc == 2 &&
        (shell_integer(words.bytes + words.offsets[1], &code) || code < 0 ||
         code > 255)) {
      put("exit expects 0..255\n");
      status(2, PROCESS_EXITED, 0);
      return;
    }
    Exit(code);
  }
  if (streq(command, "clear")) {
    if (usage(1, 1))
      return;
    clear_next = 1;
    status(0, PROCESS_EXITED, 0);
    return;
  }
  if (streq(command, "help")) {
    if (usage(1,2)) return;
    if(words.argc==2){
      const ShellCommand* item=shell_command(argument(1));
      if(!item){put("help: unavailable command\n");status(1,PROCESS_EXITED,0);return;}
      put(item->usage);put("\n");put(item->details);put("\n");
    }else{help_catalog();}
  } else if (streq(command, "pwd")) {
    if (usage(1, 1))
      return;
    put("/");
    put(cwd);
    put("\n");
  } else if (streq(command, "cd")) {
    if (usage(1, 2))
      return;
    const char* target=words.argc==1?"/":argument(1);
    if(path_prefix(target,"~")){target=target[1]?target+1:"/";}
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
  } else if (streq(command, "history")) {
    if (usage(1, 1))
      return;
    for (u32 i = history_total - history_count; i != history_total; i++) {
      integer((i32)(i + 1));
      put(" ");
      put(history[i % 16]);
      put("\n");
    }
  } else if (entry && entry->kind == 1) {
    external(0);
    return;
  } else if (entry && entry->kind == 5) {
    if (!writable_session())
      return;
    int dual = streq(command, "cp") || streq(command, "mv");
    if (words.argc != (dual ? 3u : 2u)) {
      put("usage: ");
      put(entry->usage);
      put("\n");
      status(2, PROCESS_EXITED, 0);
      return;
    }
    int boot_copy = streq(command, "cp") && path_prefix(argument(1), "/boot");
    static char paths[2][SHELL_PATH_BYTES];
    for (u32 i=0;i<words.argc;++i) {
      const char* value=argument(i);
      char* path=paths[i==2];
      if (boot_copy && i == 0)
        value = "cp-boot";
      if (i == 1 || (dual && i == 2)) {
        int boot_source = boot_copy && i == 1;
        if (boot_source ? raw_path("", value[5] ? value + 5 : "/", path)
                        : home_path(value, path)) {
          put("path outside grant or too long\n");
          status(1, PROCESS_EXITED, 0);
          return;
        }
        if (!*path)
          copy(path, ".");
        value = path;
      }
      args[i]=value;
    }
    u32 rights = FS_LOOKUP;
    if (streq(command, "touch"))
      rights |= FS_CREATE | FS_WRITE;
    else if (streq(command, "mkdir"))
      rights |= FS_CREATE;
    else if (streq(command, "rm") || streq(command, "rmdir"))
      rights |= FS_REMOVE;
    else if (streq(command, "mv"))
      rights |= FS_REMOVE | FS_CREATE;
    else
      rights |= FS_READ | FS_WRITE | FS_CREATE;
    external(rights, boot_copy);
    return;
  } else if (entry && entry->kind == 2) {
    int ls = streq(command, "ls");
    u32 index = 1;
    if (ls && index < words.argc && words.bytes[words.offsets[index]] == '-') {
      const char *option = words.bytes + words.offsets[index++];
      if (!streq(option, "-a") && !streq(option, "-l") &&
          !streq(option, "-la") && !streq(option, "-al")) {
        put("usage: ls [-a|-l|-la|-al] [path]\n");
        status(2, PROCESS_EXITED, 0);
        return;
      }
    }
    u32 maximum = index + 1;
    if (words.argc > maximum || (!ls && words.argc != index + 1) ||
        words.argc < index) {
      put("usage: ");
      put(entry->usage);
      put("\n");
      status(2, PROCESS_EXITED, 0);
      return;
    }
    static char path[SHELL_PATH_BYTES];
    const char *target = index == words.argc ? "." : argument(index);
    int boot = path_prefix(target, "/boot");
    if (boot ? raw_path("", target[5] ? target + 5 : "/", path)
             : home_path(target, path)) {
      put("path outside grant or too long\n");
      status(1, PROCESS_EXITED, 0);
      return;
    }
    if (!*path)
      copy(path, ".");
    /* Replace the path with a normalized grant-relative argument, preserving
     * command/options. No ambient cwd or global path enters the worker. */
    args[index]=path;
    words.argc=index+1;
    if (boot) args[0]=ls?"ls-boot":"cat-boot";
    external(boot ? 0 : FS_READ | FS_LOOKUP | (ls ? FS_ENUM : 0), boot);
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
static int starts(const char *s, const char *prefix) {
  while (*prefix)
    if (*s++ != *prefix++)
      return 0;
  return 1;
}
static void complete_input(void) {
  static sino::shell_completion::Word word;
  if(sino::shell_completion::locate(line,length,editor.cursor,word)<0){return;}
  if(word.command){
    char common[256]{};u32 matches=0;
    for(const auto& command:shell_commands){if(!starts(command.name,word.prefix)){continue;}
      if(!matches){copy(common,command.name);}else{u32 i=0;while(common[i]&&common[i]==command.name[i]){++i;}common[i]=0;}++matches;
    }
    if(!matches){return;}
    if(matches>1&&strlen(common)==strlen(word.prefix)){
      render_edit(1);for(const auto& command:shell_commands){if(starts(command.name,word.prefix)){put(command.name);put("\n");}}
    }else if(sino::fs_client::replace_word(line,sizeof(editor.text),length,editor.cursor,word.begin,word.end,common,matches==1)<0){return;}
  }else{
    static char parent[FILE_V2_PATH_BYTES],spelling[FILE_V2_PATH_BYTES];
    copy(spelling,word.prefix);u32 prefix=0;
    for(u32 i=0;spelling[i];++i){if(spelling[i]=='/'){prefix=i+1;}}
    memcpy(parent,spelling,prefix);parent[prefix]=0;
    const char* search=prefix?parent:".";int searchRoot=0;
    if(path_prefix(search,"/boot")){searchRoot=StartBootDirectory();if(searchRoot<=0){return;}search=search[5]&&search[6]?search+6:".";}
    else if(path_prefix(search,"/home/user")){search=search[10]?search+10:"/";}
    else if(path_prefix(search,"~")){search=search[1]?search+1:"/";}
    sino::fs_client::Completion result;
    if(filesystem.complete(files,search,word.prefix+prefix,result,searchRoot)<0||!result.matches){return;}
    if(strlen(result.common)>strlen(word.prefix+prefix)||result.matches==1){
      spelling[prefix]=0;
      if(filesystem.apply_completion(line,sizeof(editor.text),length,editor.cursor,word.begin,word.end,spelling)<0){return;}
    }else{
      render_edit(1);
      for(u32 i=0;i<result.stored;++i){const auto* candidate=filesystem.candidate(i);char escaped[1021];
        sino::directory_v2::EntryView entry{};entry.name=candidate->name;entry.name_bytes=candidate->bytes;
        if(sino::fs_client::display_name(entry,escaped,sizeof(escaped))==S_OK){put(escaped);put("\n");}}
      if(result.more){put("... more matches\n");}
    }
  }
  render_edit(0);
}
static void edit_key(int key) {
  if (key == 328) {
    if (recall < 0)
      copy(draft, line);
    if ((u32)(recall + 1) < history_count)
      recall++;
    if (recall >= 0)
      line_set(&editor, history[(history_total - 1 - (u32)recall) % 16]);
  } else if (key == 336) {
    if (recall >= 0) {
      recall--;
      line_set(&editor, recall < 0
                            ? draft
                            : history[(history_total - 1 - (u32)recall) % 16]);
    }
  } else if (key == 12) {
    render_edit(2);
    return;
  } else if (key == 9) {
    complete_input();
    return;
  } else
    line_key(&editor, key);
  render_edit(0);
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
    Log("gsh requires an interactive session\n");
    return 2;
  }
  sino::fs_client::Memory memory{nullptr,
    [](void*,u32 bytes)->void*{u32 p=AnonMap(bytes);return AnonMapStatus(p)==S_OK?(void*)p:nullptr;},
    [](void*,void* p){AnonUnmap(p);}};
  if(filesystem.initialize(root,memory)<0 || GetCwd(cwd,sizeof(cwd))<0){return 1;}
  // Two lazy ranges, one for the command and one for the redirection target.
  expanded=(char*)AnonMap(2*STARTUP_MAX);
  if (AnonMapStatus((u32)expanded) || setenv("HOME","/home/user",0) ||
      setenv("PATH","/boot",0) || setenv("PWD",cwd,1)) return 1;
  filesystem.sync_cwd(cwd);
  copy(cwd,filesystem.cwd());
  u32 historyAddress=AnonMap(16*SHELL_LINE);
  if(AnonMapStatus(historyAddress)!=S_OK){filesystem.release();return 1;}
  history=(char (*)[SHELL_LINE])historyAddress;
  TerminalInfo display;
  u32 columns = 120, rows = 25;
  if (TerminalGetInfo(terminal, &display) == 0) {
    columns = display.width;
    rows = display.height;
  }
  if (columns >= 56)
    for (u32 row = 0; row < BANNER_ROWS; row++) {
      put(banner[row][0]);
      put("    ");
      put(banner[row][1]);
      put("\n");
    }
  shellMode=startup ? (argc==1?argv[0]:"") : (cli.argc==1?cli.bytes:"");
  writable = streq(shellMode,"shell-write");
  FileStatV2 workspace{};
  if(FileGetStatV2(root,&workspace)<0){return 1;}
#ifdef SINO_SHELL_BRIDGE
  writable = writable || streq(shellMode, "shell-commit-test");
#endif
  writable=writable&&!workspace.readonly;
  put("SINO user Shell\nSINO 0.10 | ");
  integer((i32)columns);
  put(" x ");
  integer((i32)rows);
  put(writable ? "\n/ = /home/user (read-write)\n"
               : "\n/ = /home/user (read-only)\n");
  put("Type help for commands.\n");
  prompt();
  char utf[4];
  u32 utf_used = 0, utf_need = 0;
  for (;;) {
    TerminalEvent event;
    if (TerminalNextEvent(terminal, &event) == 0) {
      if (event.type == TERM_TEXT) {
        input[0] = (char)event.value;
        position = 0;
        available = 1;
        goto consume;
      }
      if (event.type == TERM_EOF) {
        render_edit(1);
        if (length && !rejected)
          execute();
        return last_code;
      }
      if (event.type == TERM_KEY && event.value == 3) {
        render_edit(1);
        line_set(&editor, "");
        position = available;
        recall = -1;
        draft[0] = 0;
        utf_used = utf_need = 0;
        rejected = 0;
        status(130, PROCESS_CANCELED, 0);
        prompt();
      } else if (event.type == TERM_KEY) {
        utf_used = utf_need = 0;
        edit_key((int)event.value);
      } else if (event.type == TERM_RESIZE)
        render_edit(0);
      continue;
    }
    if (position == available) {
      int n = StreamRead(cli.in, input, sizeof(input));
      if (n == S_AGAIN) {
        int ready = TerminalWaitInput(terminal, 0);
        if (ready == S_CLOSED) {
          return last_code;
        }
        if (ready < 0) {
          return 1;
        }
        continue;
      }
      if (n == 0) {
        render_edit(1);
        if (length && !rejected)
          execute();
        return last_code;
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
        render_edit(1);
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
        utf_need = c >= 0xc2 && c <= 0xdf   ? 2
                   : c >= 0xe0 && c <= 0xef ? 3
                   : c >= 0xf0 && c <= 0xf4 ? 4
                                            : 1;
      utf[utf_used++] = (char)c;
      if (utf_used == utf_need) {
        result = line_insert(&editor, utf, utf_used);
        utf_used = utf_need = 0;
      }
    }
    if (result < 0) {
      render_edit(1);
      put("input rejected: invalid UTF-8 or line limit\n");
      line_set(&editor, "");
      rejected = 1;
    }
    render_edit(0);
  }
}
