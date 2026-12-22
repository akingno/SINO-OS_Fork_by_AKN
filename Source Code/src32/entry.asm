bits 32
section .start
global _start
extern _kmain, ___bss_start, ___bss_end
_start:
    cli
    ; CR0.EM prevents Ring 3 from using floating-point state the kernel does not save.
    mov eax, cr0
    or eax, 1 << 2
    mov cr0, eax
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    mov ss, ax
    mov esp, 0x80000
    cld
    xor eax, eax
    mov edi, ___bss_start
    mov ecx, ___bss_end
    sub ecx, edi
    rep stosb
    call _kmain
.stop:
    cli
    hlt
    jmp .stop

section .text
global _idle_halt
_idle_halt:
    sti
    hlt
    ret

extern _irq_dispatch, _fault_resume, _fault_expected
%assign i 0
%rep 256
global _isr%+i
_isr%+i:
%if i != 8 && i != 10 && i != 11 && i != 12 && i != 13 && i != 14 && i != 17 && i != 21 && i != 29 && i != 30
    push dword 0
%endif
    push dword i
    jmp interrupt_common
%assign i i+1
%endrep
interrupt_common:
    pushad
    cld
    mov ax, 0x10
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
    push esp
    call _irq_dispatch
    add esp, 4
    cli
    test byte [esp+44], 3
    jz restore_kernel
    call _task_irq_tail
restore_user:
    mov ax, 0x23
    mov ds, ax
    mov es, ax
    mov fs, ax
    mov gs, ax
restore_kernel:
    popad
    add esp, 8
    iretd

extern _task_first_entry, _task_irq_tail
global _task_thread_entry
_task_thread_entry:
    call _task_first_entry
    mov esp, eax
    jmp restore_user

; cdecl: task_switch(u32* saved_esp, u32 next_esp). Both contexts have IF=0.
global _task_switch
_task_switch:
    mov eax, [esp+4]
    mov edx, [esp+8]
    push ebp
    push ebx
    push esi
    push edi
    mov [eax], esp
    mov esp, edx
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret

extern _task_double_fault
global _task_double_fault_entry
_task_double_fault_entry:
    cld
    call _task_double_fault
.stop:
    cli
    hlt
    jmp .stop

global _run_native, _native_exit, _test_page_fault, _test_invalid_opcode
_run_native:
    push ebp
    push ebx
    push esi
    push edi
    mov [native_stack], esp
    mov eax, [esp+20]
    call eax
native_return:
    pop edi
    pop esi
    pop ebx
    pop ebp
    ret
_native_exit:
    mov esp, [native_stack]
    jmp native_return
_test_page_fault:
    mov dword [_fault_resume], .resume
    mov dword [_fault_expected], 14
    mov dword [0x40000000], 0xcafebabe
.resume:
    ret
_test_invalid_opcode:
    mov dword [_fault_resume], .resume
    mov dword [_fault_expected], 6
    ud2
.resume:
    ret
section .rdata
global _isr_table
_isr_table:
%assign i 0
%rep 256
    dd _isr%+i
%assign i i+1
%endrep
section .bss
align 4
native_stack resd 1
