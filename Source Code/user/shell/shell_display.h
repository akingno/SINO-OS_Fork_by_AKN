#pragma once
struct ShellJob;

// A display builtin owns only this invocation's output buffer. Diagnostics
// flush earlier data first, including when both roles share one stream.
struct ShellDisplay {
  u32 err;
  u8 fg=palette.index[shade::Text];
  void samples();
  pavonis::Output output;
  u8 buffer[4096];
  static int send(int handle,const void* bytes,u32 n) {
    int rc=paint(handle,bytes,n,palette.index[shade::Text]);
    return rc<0 ? rc : (int)n;
  }
  static int parked(int handle,const void* bytes,u32 n) {
    return StreamWrite(handle,bytes,n);
  }
  ShellDisplay(u32 data,u32 diagnostic,bool pipeline=false):err(diagnostic) {
    output.bind(data,buffer,sizeof(buffer),pipeline ? parked : send);
  }
  int flush() {
    if (output.sink==send && !output.error && output.used) {
      output.error=paint(output.handle,buffer,output.used,fg);
      output.used=0;
    }
    return output.flush();
  }
  void put(const char* text) { output.write(text,strlen(text)); }
  void integer(i32 value) {
    if (value<0) put("-");
    char text[12];
    number(value<0?0u-(u32)value:(u32)value,text);
    put(text);
  }
  int fail(int code,const char* message) {
    flush();
    if (paint(err,message,strlen(message),palette.index[shade::Error])<0) return 1;
    return code;
  }
  void job(const ShellJob& j);
  void catalog();
  int run(const char* command);
};
