bits 32
section .start progbits alloc exec nowrite align=16
global user_start:function (end-user_start)
extern APP_MAIN
extern pavonis_startup
user_start:
    cld
    and esp, -16
    call pavonis_startup
    sub esp, 4
    test eax, eax
    jz .legacy
    push dword [eax+20]
    push dword [eax+16]
    push dword [eax+8]
    jmp .invoke
.legacy:
    push eax
    push eax
    push eax
.invoke:
    call APP_MAIN
    mov ebx, eax
    mov eax, 0x100
    int 0x80
.stop: jmp .stop
end:
%include "user/platform/runtime/elf/note.inc"
