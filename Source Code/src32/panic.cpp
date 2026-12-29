#include "panic.h"
#include "serial_log.h"
#include "console.h"
#include "crash.h"
#include "task/task.h"

extern "C" char __text_end;

static void beginReport() {
  cli();
  static bool reporting;
  if (reporting) { for (;;) halt(); }
  reporting=true;
  serial_log::emergency();
}

[[noreturn]] static void finish(const char* message,u32 vector,u32 error,const Frame& frame) {
  u32 bottom,top;
  task::diagnosticStack(bottom,top);
  crash::Trace trace;
  trace.collect(frame,bottom,top,0x11000,(u32)&__text_end,[](u32){ return true; });
  trace.print();
  console_panic(message,vector,error,trace.pc,trace.count);
  if (frame.vector==8) pr_debug("TASK double fault halted\n");
  for (;;) halt();
}

void panic_exception(const Frame* f,u32 sp,u32 address) {
  beginReport();
  KLOG_PANIC("cpu","exception","vector",f->vector);
  const char* message=f->vector==8?"double fault":crash::kind(f->vector);
  pr_debug("KERNEL exception: ");
  pr_debug(message);
  crash::registers(*f,sp,address);
  finish(message,f->vector,f->error,*f);
}

void panic(const char* s,u32 v,u32 e) {
  beginReport();
  KLOG_PANIC("kernel","halt","caller",__builtin_return_address(0));
  pr_debug("KERNEL PANIC: ");
  pr_debug(s);
  crash::field(" ",v);
  crash::field(" ",e);
  pr_debug("\n");
  Frame frame{};
  frame.eip=(u32)__builtin_return_address(0);
  frame.ebp=*(const u32*)__builtin_frame_address(0);
  finish(s,v,e,frame);
}
