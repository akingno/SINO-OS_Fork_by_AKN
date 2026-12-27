#include "process_info.h"
// Shell commands keep diagnostics separate from pipeline data.
#include "stream.h"
#include "gsh_parse.h"
#include "shell_echo.h"
static int put(const char*);
#include "file_commands.h"
static u32 errorStream;
// Each diagnostic fits in one short write, including its trailing newline.
template<class... Parts> static void diagnostic(Parts... parts) {
  char line[256];
  u32 used=0;
  const char* fragments[]={parts...};
  for (const char* part : fragments)
    while (*part && used<sizeof(line)-1) line[used++]=*part++;
  line[used++]='\n';
  StreamWriteAll(errorStream,line,used);
}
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
  if (const auto* d=StartupVector()) { cli={(u32)argc,d->out,argv}; input=d->in; errorStream=d->err; }
  else {
    static CliInfo legacy;
    static char* args[RUN_ARGC+1];
    if (CliArguments(&legacy,args,RUN_ARGC+1)<0) return 2;
    input=legacy.in; errorStream=legacy.err;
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
  if (filter && fileStatus>=0) {
    if (fileStatus==2) diagnostic("usage: ",command,streq(command,"grep") ? " pattern [file]" : " [file]");
    return fileStatus;
  }
  if (fileStatus==S_CLOSED) return 1;
  if (fileStatus<0) {
    char text[12]; number(0u-(u32)fileStatus,text);
    diagnostic(command,": file error -",text);
    return 1;
  }
  if (fileStatus!=file_commands::NotAFileCommand) return 0;
  if (streq(command, "dmesg")) return dmesg(cli.argc,cli.argv);
  if (streq(command, "calc")) return calc::execute(cli.argc,cli.argv);
  if (streq(command, "ps")) {
    if (cli.argc != 1) { diagnostic("usage: ps"); return 2; }
    auto* entries = static_cast<ProcessInfoV2*>((void*)AnonMap(64 * sizeof(ProcessInfoV2)));
    if (AnonMapStatus((u32)entries) != S_OK) { diagnostic("ps: not enough memory"); return 1; }
    ProcessList list{sizeof(ProcessList), 2, (u32)entries, 64, sizeof(ProcessInfoV2), 0};
    if (ListProcesses(&list)) { diagnostic("ps: list failed"); AnonUnmap(entries); return 1; }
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
      diagnostic("echo: unsupported escape");
      return 2;
    }
    return StreamWriteAll(cli.out,out.data,bytes)<0 ? 1 : 0;
  }
  diagnostic("unknown command"); return 127;
}
