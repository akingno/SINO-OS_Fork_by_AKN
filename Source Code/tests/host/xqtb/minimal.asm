bits 32
global user_start:function (finish-user_start)
section .text
user_start:
    xor ebx,ebx
%ifdef LINUX
    mov eax,1
%else
    mov eax,0x100
%endif
    int 0x80
    jmp $
finish:
%ifndef LINUX
section .note.pavonis note alloc noexec nowrite align=4
dd 8,4,1
db "Pavonis",0
dd 1
%ifdef BSS
section .bss
resb 0x18000000
%endif
%endif
