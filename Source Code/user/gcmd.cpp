#include "process_info.h"
/* Small strict text tools used to exercise G3 argv and final-state contracts.
 */
#include "stream.h"
#include "gsh_parse.h"
#include "shell_echo.h"
static int put(const char*);
#include "file_commands.h"
#include "calc.h"
#include "dmesg.h"
#include "stream_commands.h"
static CommandView cli;
static int put(const char *text) {
  int rc=StreamWriteAll(cli.out,text,strlen(text));
  if (rc==S_CLOSED) Exit(1);
  return rc;
}
int main(int argc, char** argv) {
  u32 input;
  if (const auto* d=StartupVector()) { cli={(u32)argc,d->out,argv}; input=d->in; }
  else {
    static CliInfo legacy;
    static char* args[RUN_ARGC+1];
    if (CliArguments(&legacy,args,RUN_ARGC+1)<0) return 2;
    input=legacy.in;
    cli={legacy.argc,legacy.out,args};
  }
  StartInfo start;
  if (QueryStartInfo(&start) || start.policy != PROCESS_STRICT || start.caps ||
      !cli.argc || TerminalCurrent() < 0
      )
    return 2;
  const char *command = cli.argv[0];
  const bool filter=streq(command,"cat") || streq(command,"grep") || streq(command,"wc");
  int fileStatus=filter ? stream_commands::execute(cli,input) : file_commands::execute(cli);
  if (filter && fileStatus>=0) return fileStatus;
  if (fileStatus==S_CLOSED) return 1;
  if(fileStatus!=file_commands::NotAFileCommand){if(fileStatus<0){char text[12];number(0u-(u32)fileStatus,text);put("file error -");put(text);put("\n");}return fileStatus<0?1:0;}
  if (streq(command, "dmesg")) return dmesg(cli.argc,cli.argv);
  if (streq(command, "calc")) return calc::execute(cli.argc,cli.argv);
  if (streq(command, "ps")) {
    if (cli.argc != 1) { return 2; }
    auto* entries = static_cast<ProcessInfoV2*>((void*)AnonMap(64 * sizeof(ProcessInfoV2)));
    if (AnonMapStatus((u32)entries) != S_OK) { return 1; }
    ProcessList list{sizeof(ProcessList), 2, (u32)entries, 64, sizeof(ProcessInfoV2), 0};
    if (ListProcesses(&list)) { AnonUnmap(entries); return 1; }
    put("PID PPID STATE CLASS LEVEL START CPU_US RESIDENT_KIB NAME\n");
    for (u32 i = 0; i < list.count; ++i) {
      const auto& p = entries[i]; char text[21];
      const u64 fields[] = {p.pid, p.parent_pid};
      for (u64 field : fields) { process_number(field, text); put(text); put(" "); }
      static const char* states[] = {"empty ", "active ", "cleaning ", "building ", "terminating ", "waiting ", "stopped "};
      put(p.state <= PROCESS_STATE_STOPPED ? states[p.state] : "unknown ");
      put(p.scheduling_class == SCHED_CLASS_SYSTEM ? "system " : p.scheduling_class == SCHED_CLASS_KERNEL ? "kernel " : "user ");
      process_number(p.scheduling_level, text); put(text); put("/"); process_number(p.scheduling_levels, text); put(text); put(" ");
      process_number(p.started.hour, text); put(text); put(":");
      process_number(p.started.minute, text); put(text); put(":");
      process_number(p.started.second, text); put(text); put(" ");
      process_number(p.cpu_us, text); put(text); put(" ");
      process_number((u64)p.resident_pages * 4, text); put(text); put(" "); put(p.name); put("\n");
    }
    AnonUnmap(entries); return 0;
  }
  if (streq(command, "echo")) {
    file_commands::EchoText out{};
    int bytes = out.render(cli.argv+1,cli.argc-1);
    if (bytes < 0) {
      put("echo: unsupported escape\n");
      return 2;
    }
    return StreamWriteAll(cli.out,out.data,bytes)<0 ? 1 : 0;
  }
  put("unknown command\n"); return 127;
}
