bits 32
section .start
global _user_start
extern _main
extern _sino_startup
_user_start:
    cld
    and esp, -16
    call _sino_startup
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
    call _main
    mov ebx, eax
    mov eax, 0x100
    int 0x80
.stop: jmp .stop
