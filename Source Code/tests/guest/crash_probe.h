#pragma once
namespace crashprobe {
__attribute__((noinline,noclone)) static int leaf(int x) {
  volatile int saved=x;
  asm volatile("ud2" ::: "memory");
  return saved;
}
__attribute__((noinline,noclone)) static int middle(int x) { return leaf(x)+1; }
__attribute__((noinline,noclone)) static int outer(int x) { return middle(x)+1; }
static int overflow(void*) {
  asm volatile("1: subl $4096,%esp; movl $1,(%esp); jmp 1b");
  __builtin_unreachable();
}
static int run(const char* mode) {
  if (streq(mode,"read")) asm volatile("movl 0,%%eax" ::: "eax");
  if (streq(mode,"write")) asm volatile("movl $1,0");
  if (streq(mode,"code")) asm volatile("movb $0,0x40000020");
  if (streq(mode,"div")) asm volatile("xorl %%ecx,%%ecx; divl %%ecx" ::: "ecx","eax","edx","cc");
  if (streq(mode,"ud")) asm volatile("ud2");
  if (streq(mode,"chain")) return outer(17);
  if (streq(mode,"broken")) asm volatile("movl $0,4(%ebp); ud2");
  if (streq(mode,"main")) return overflow(nullptr);
  if (streq(mode,"worker")) {
    int tid=pavonis::thread::create(overflow);
    ThreadResult result{};
    return pavonis::thread::join(tid,&result,100);
  }
  return 1;
}
}
