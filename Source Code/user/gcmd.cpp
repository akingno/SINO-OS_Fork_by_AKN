#include "process_info.h"
/* Small strict text tools used to exercise G3 argv and final-state contracts.
 */
#include "stream.h"
#include "gsh_parse.h"
#include "shell_echo.h"
static CliInfo cli;
static int put(const char *text) {
  u32 written;
  return StreamWriteAllFor(cli.out, text, strlen(text), 300, &written);
}
#include "file_commands.h"
int main(void) {
  StartInfo start;
  if (QueryStartInfo(&start) || start.policy != PROCESS_STRICT || start.caps ||
      QueryCliInfo(&cli) || !cli.argc || TerminalCurrent() < 0
      )
    return 2;
  int fileStatus=file_commands::execute(cli);
  if(fileStatus!=file_commands::NotAFileCommand){if(fileStatus<0){char text[12];number(0u-(u32)fileStatus,text);put("file error -");put(text);put("\n");}return fileStatus<0?1:0;}
  const char *command = cli.bytes + cli.offsets[0];
  if (streq(command, "ps")) {
    if (cli.argc != 1) { return 2; }
    auto* entries = static_cast<ProcessInfoV2*>((void*)AnonMap(64 * sizeof(ProcessInfoV2)));
    if (AnonMapStatus((u32)entries) != S_OK) { return 1; }
    ProcessList list{sizeof(ProcessList), 2, (u32)entries, 64, sizeof(ProcessInfoV2), 0};
    if (ListProcesses(&list)) { AnonUnmap(entries); return 1; }
    put("PID PPID STATE CLASS LEVEL START CPU_US RESIDENT_KIB NAME\n");
    for (u32 i = 0; i < list.count; ++i) {
      const auto& p = entries[i]; char text[21];
      const u64 fields[] = {p.pid, p.parent_pid, p.state};
      for (u64 field : fields) { process_number(field, text); put(text); put(" "); }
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
    static char out[3072];
    int bytes = shell_echo(cli.bytes, cli.offsets + 1, cli.argc - 1,
                           out, sizeof(out));
    if (bytes < 0) {
      put("echo: unsupported escape\n");
      return 2;
    }
    u32 written;
    return StreamWriteAllFor(cli.out, out, (u32)bytes, 300, &written) < 0;
  }
  put("unknown command\n"); return 127;
}
