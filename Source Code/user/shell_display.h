#pragma once
struct ShellJob;

// A display builtin owns only this invocation's output buffer. Diagnostics
// flush earlier data first, including when both roles share one stream.
struct ShellDisplay {
  u32 err;
  sino::Output output;
  u8 buffer[4096];
  static int send(int handle,const void* bytes,u32 n) {
    int rc=shell_write(handle,bytes,n);
    return rc<0 ? rc : (int)n;
  }
  static int parked(int handle,const void* bytes,u32 n) {
    return StreamWrite(handle,bytes,n);
  }
  ShellDisplay(u32 data,u32 diagnostic,bool pipeline=false):err(diagnostic) {
    output.bind(data,buffer,sizeof(buffer),pipeline ? parked : send);
  }
  int flush() { return output.flush(); }
  void put(const char* text) { output.write(text,strlen(text)); }
  void integer(i32 value) {
    if (value<0) put("-");
    char text[12];
    number(value<0?0u-(u32)value:(u32)value,text);
    put(text);
  }
  int fail(int code,const char* message) {
    flush();
    if (shell_write(err,message,strlen(message))<0) return 1;
    return code;
  }
  void job(const ShellJob& j);
  void catalog();
  int run(const char* command);
};
