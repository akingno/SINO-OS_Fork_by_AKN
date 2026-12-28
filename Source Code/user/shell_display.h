#pragma once
struct ShellJob;

// A display builtin owns only this invocation's output buffer. Diagnostics
// flush earlier data first, including when both roles share one stream.
struct ShellDisplay {
  u32 out,err;
  int error=0;
  u32 used=0;
  char buffer[4096];
  ShellDisplay(u32 data,u32 diagnostic):out(data),err(diagnostic) {}
  int flush() {
    if (!error && used) error=StreamWriteAll(out,buffer,used);
    used=0;
    return error;
  }
  void put(const char* text) {
    if (error) return;
    u32 n=strlen(text);
    if (n>sizeof(buffer)-used && flush()<0) return;
    if (n>=sizeof(buffer)) { error=StreamWriteAll(out,text,n); return; }
    memcpy(buffer+used,text,n);
    used+=n;
  }
  void integer(i32 value) {
    if (value<0) put("-");
    char text[12];
    number(value<0?0u-(u32)value:(u32)value,text);
    put(text);
  }
  int fail(int code,const char* message) {
    flush();
    if (StreamWriteAll(err,message,strlen(message))<0) return 1;
    return code;
  }
  void job(const ShellJob& j);
  void catalog();
  int run(const char* command);
};
