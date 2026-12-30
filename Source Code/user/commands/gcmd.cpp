#include "../platform/include/process_info.h"
// Shell commands keep diagnostics separate from pipeline data.
#include "../platform/include/stream.h"
#include "shell_text.h"
#include "../platform/include/output.h"
#include "../platform/include/status_text.h"
#include "../platform/include/clock_text.h"
#include "../platform/include/system_stats.h"
#include "pavofetch.h"
#include "shell_echo.h"
static int put(const char*);
#include "file_commands.h"
static CommandView cli;
static u32 errorStream;
static StreamInfo outputInfo;
static pavonis::Output output;
static int& outputError=output.error;
static u8 pending[STREAM_IO_MAX];

#ifdef PAVONIS_SHELL_BRIDGE
static u32 fileWrites;
#endif
// Never replay a confirmed prefix after an error. Pipes and terminals go
// straight to the blocking SDK writer, even for small fragments.
static int sendOutput(int handle,const void* data,u32 bytes) {
  if (outputError) return outputError;
#ifdef PAVONIS_SHELL_BRIDGE
  if (outputInfo.type==STREAM_FILE) ++fileWrites;
#endif
  int rc=shell_write(handle,data,bytes,outputInfo.type);
  return rc<0 ? rc : (int)bytes;
}
static int flushOutput() { return output.flush(); }
static int writeOutput(const void* data,u32 bytes) { return output.write(data,bytes); }
// Each diagnostic fits in one short write, including its trailing newline.
template<class... Parts> static void diagnostic(Parts... parts) {
  flushOutput();
  char line[256];
  u32 used=0;
  const char* fragments[]={parts...};
  for (const char* part : fragments)
    while (*part && used<sizeof(line)-1) line[used++]=*part++;
  line[used++]='\n';
  int rc=shell_write(errorStream,line,used);
  if (!outputError && rc<0) outputError=rc;
}
#include "calc.h"
#include "dmesg.h"
#include "stream_commands.h"
#include "tee.h"
static void fileError(const char* name,int rc) {
  char code[12]; number(0u-(u32)rc,code);
  if (streq(cli.argv[0],"ls")) {
    diagnostic("ls: metadata error -",code,": ",name," (",StatusText(rc),")");
    return;
  }
  static char safe[4*FILE_V2_PATH_BYTES];
  if ((streq(cli.argv[0],"cp") || streq(cli.argv[0],"rm")) && strlen(name)<FILE_V2_PATH_BYTES) {
    const char hex[]="0123456789ABCDEF";
    char* dst=safe;
    for (const char* p=name;*p;++p) {
      const u8 ch=(u8)*p;
      if (ch<32 || ch>=127 || ch=='\\') {
        *dst++='\\'; *dst++='x'; *dst++=hex[ch>>4]; *dst++=hex[ch&15];
      } else { *dst++=*p; }
    }
    *dst=0;
    name=safe;
  }
  // A rejected operand can itself exceed the normal diagnostic buffer.
  const char* parts[]={cli.argv[0],": file error -",code,": ",*name?name:"''"," (",StatusText(rc),")\n"};
  for (const char* part:parts)
    if (shell_write(errorStream,part,strlen(part))<0) break;
}
static int inputError(const char* path,int rc) {
  const char* prefix=filter_args::stdinOperand(path) ? "" : "/";
  if (rc==order_filters::SortFull) {
    diagnostic("sort: 8 MiB budget exceeded (input and line indexes)");
  } else if (rc==order_filters::LineFull) {
    diagnostic("uniq: line exceeds 4 MiB");
  } else if (rc==line_filters::QueueFull) {
    diagnostic("tail: stdin exceeds 4 MiB queue budget");
  } else if (rc==stream_commands::SameFile) {
    diagnostic(cli.argv[0],": input and output are the same file: ",prefix,path);
  } else {
    char code[12]; number(0u-(u32)rc,code);
    diagnostic(cli.argv[0],": file error -",code,": ",prefix,path," (",StatusText(rc),")");
  }
  return outputError;
}
static int put(const char *text) {
  int rc=writeOutput(text,strlen(text));
  if (rc==S_CLOSED) Exit(1);
  return rc;
}
// Largest line is free (three 20-digit counters and fixed labels).
struct StatLine {
  char data[96]{};
  void add(const char* text) { memcpy(data+strlen(data),text,strlen(text)+1); }
  void decimal(u64 value) { process_number(value,data+strlen(data)); }
  bool elapsed(const SystemSnapshot& sample) {
    clock_text::Elapsed time{};
    if (!clock_text::elapsed(sample.ticks,sample.ticks_hz,time)) { return false; }
    decimal(time.days);
    add("d ");
    char* p=data+strlen(data);
    clock_text::pair(p,time.hours); p[2]=':';
    clock_text::pair(p+3,time.minutes); p[5]=':';
    clock_text::pair(p+6,time.seconds);
    return true;
  }
};
static int fetchSystem(const SystemSnapshot& sample) {
  namespace fetch=pavonis::fetch;
  TerminalInfo info{};
  const bool terminal=TerminalGetInfo(TerminalCurrent(),&info)==S_OK;
  fetch::Display display{};
  display.configure(getenv("PVSH_DISPLAY"),outputInfo.type==STREAM_TERMINAL ? info.width : 0);
  StatLine os{},cpu{},time{},memory{},size{};
  os.add(branding::product); os.add(" "); os.add(branding::arch);
  const auto name=pavonis::cpu::read();
  cpu.add(name.text);
  if (!name.brand) {
    if (name.text[0]) { cpu.add(" "); }
    cpu.add(branding::arch);
  }
  if (!time.elapsed(sample)) { time.add("unavailable"); }
  system_stats::MemoryKiB mem{};
  if (system_stats::memory(sample,mem)) {
    memory.decimal(mem.used); memory.add(" / "); memory.decimal(mem.total);
    memory.add(" KiB managed");
  } else { memory.add("unavailable"); }
  if (terminal) {
    size.decimal(info.width); size.add(" x "); size.decimal(info.height);
  } else { size.add("unavailable"); }
  fetch::Field fields[6];
  u32 n=0;
  fields[n++]={"OS",os.data};
  if (display.shell) { fields[n++]={"Shell",branding::shell}; }
  fields[n++]={"CPU",cpu.data};
  fields[n++]={"Uptime",time.data};
  fields[n++]={"Memory",memory.data};
  fields[n++]={"Terminal",size.data};
  return fetch::render(display,fields,n,[&](const char* line,u32 bytes) {
    // Only generated SGR and sanitized fields may bypass shell_write.
    if (display.width) { return StreamWriteAll(cli.out,line,bytes); }
    return writeOutput(line,bytes);
  });
}
static int systemCommand(const char* command) {
  if (cli.argc!=1) { diagnostic("usage: ",command); return 2; }
  SystemSnapshot sample{};
  if (QuerySystemSnapshot(&sample)!=S_OK || sample.size!=sizeof(sample) ||
      sample.version!=SYSTEM_SNAPSHOT_VERSION) {
    diagnostic(command,": system snapshot unavailable");
    return 1;
  }
  if (streq(command,"pavofetch")) { return fetchSystem(sample); }
  StatLine line{};
  if (streq(command,"uptime")) {
    line.add("up ");
    if (!line.elapsed(sample)) {
      diagnostic("uptime: invalid tick frequency");
      return 1;
    }
  } else {
    system_stats::MemoryKiB mem{};
    if (!system_stats::memory(sample,mem)) {
      diagnostic("free: invalid memory counters");
      return 1;
    }
    line.add("KiB total="); line.decimal(mem.total);
    line.add(" used="); line.decimal(mem.used);
    line.add(" free="); line.decimal(mem.free);
  }
  line.add("\n");
  return put(line.data)<0 ? 1 : 0;
}
#include "daily.h"
static int run(int argc,char** argv) {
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
  if (QueryStreamInfo(cli.out,&outputInfo)<0) return 1;
  bool buffered=outputInfo.type==STREAM_FILE;
#ifdef PAVONIS_SHELL_BRIDGE
  if (buffered && getenv("PAVONIS_TEST_DIRECT")) buffered=false;
#endif
  output.bind(cli.out,pending,buffered ? sizeof(pending) : 0,sendOutput);
  const char *command = cli.argv[0];
  if (streq(command,"uptime") || streq(command,"free") || streq(command,"pavofetch")) {
    return systemCommand(command);
  }
  if (streq(command,"date")) { return daily::date(); }
  if (streq(command,"cal")) { return daily::calendar(); }
  if (streq(command,"sleep")) { return daily::sleepSeconds(); }
  if (streq(command,"seq")) { return daily::sequence(); }
  if (streq(command,"basename") || streq(command,"dirname")) { return daily::pathText(streq(command,"dirname")); }
  const auto kind=filter_args::kind(command);
  if (kind==filter_args::Kind::Tee) return tee_command::execute(cli,input,outputInfo);
  const bool filter=kind!=filter_args::Kind::Other;
  int fileStatus=filter ? stream_commands::execute(cli,input,writeOutput,&outputInfo,inputError,&output) : file_commands::execute(cli,fileError);
  if (!filter && fileStatus==listing::Full) {
    diagnostic("ls: sorting budget exceeded");
    return 1;
  }
  if (!filter && fileStatus==file_commands::Partial) return 1;
  if (filter) {
    if (fileStatus==stream_commands::Usage) {
      diagnostic("usage: ",shell_command(command)->usage);
      return 2;
    }
    if (fileStatus>=0) return fileStatus;
    if (outputError) return 0; // main reports the first write failure.
    if (fileStatus!=S_CLOSED) inputError("-",fileStatus);
    return streq(command,"grep") ? 2 : 1;
  }
  if (fileStatus==S_CLOSED) return 1;
  if (fileStatus<0) {
    char text[12]; number(0u-(u32)fileStatus,text);
    diagnostic(command,": file error -",text," (",StatusText(fileStatus),")");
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
    return writeOutput(out.data,bytes)<0 ? 1 : 0;
  }
  diagnostic("unknown command"); return 127;
}

int main(int argc,char** argv) {
  int result=run(argc,argv);
  // grep -c can have buffered a zero count while returning "no match".
  // A failed flush takes precedence over either match status.
  const bool grep=cli.argc && streq(cli.argv[0],"grep");
  if (flushOutput()<0 && (!result || grep)) {
    if (outputError!=S_CLOSED) {
      char n[12]; number(0u-(u32)outputError,n);
      diagnostic(cli.argv[0],": output error -",n," (",StatusText(outputError),")");
    }
    result=grep ? 2 : 1;
  }
#ifdef PAVONIS_SHELL_BRIDGE
  if ((line_filters::fileBytes || line_filters::queuePeak) && getenv("PAVONIS_TEST_LINES")) {
    char text[21];
    process_number(line_filters::fileBytes,text);
    Log("TAIL READ "); Log(text);
    process_number(line_filters::queuePeak,text);
    Log(" QUEUE "); Log(text); Log("\n");
  }
  if (fileWrites && getenv("PAVONIS_TEST_COUNT")) {
    char n[12]; number(fileWrites,n);
    Log("GCMD OUTPUT CALLS "); Log(n); Log("\n");
  }
#endif
  return result;
}
