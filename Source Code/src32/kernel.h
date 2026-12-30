#ifndef PAVONIS_KERNEL_H
#define PAVONIS_KERNEL_H
#include "types.h"
#include "x86.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
  u32 edi, esi, ebp, esp, ebx, edx, ecx, eax, vector, error, eip, cs, eflags;
} Frame;
extern volatile u32 ticks, keyboard_irqs;
u64 kernel_ticks64(void);
extern u32 fault_resume, fault_expected, fault_count;
void arch_init(void);
void arch_double_fault_gate(u16 selector);
int key_read(void);
bool key_pending(void);
int key_job_control(bool capture,bool consume);
void test_page_fault(void);
void test_invalid_opcode(void);
void shell_bridge_init(void);
void shell_bridge_poll(void);
void shell_bridge_irq(void);
void kernel_tests(void);
#ifdef __cplusplus
}
#endif
#endif
