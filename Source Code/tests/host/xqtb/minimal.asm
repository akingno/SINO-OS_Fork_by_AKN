bits 32
global user_start:function (finish-user_start)
section .text
user_start:
%ifdef TRAP
    ud2
%endif
    mov ebx,1
%ifdef BSS
    cmp byte [area+0x17ffffff],0
    jne done
    mov byte [area],42
    mov byte [area+0x17ffffff],17
    cmp byte [area],42
    jne done
%endif
%ifdef DATA
    cld
    mov edi,bytes
    mov ecx,DATA
    mov al,0xa5
    repe scasb
    jne done
    xor eax,eax
    mov ecx,8192
    repe scasb
    jne done
%endif
%ifdef PROTECT
    ; SYS_SYSTEM_INFO must first succeed with a writable destination.
    sub esp,48
    mov eax,0x12f
    mov ebx,esp
    mov ecx,48
    xor edx,edx
    int 0x80
    test eax,eax
    jnz done
    cmp dword [esp],48
    jne done
    add esp,48
    mov eax,0x12f
    mov ebx,PROTECT
    mov ecx,48
    xor edx,edx
    int 0x80
    cmp eax,-1                 ; S_INVALID for a read-only destination
    jne done
    mov byte [PROTECT],0
%endif
    xor ebx,ebx
done:
%ifdef LINUX
    mov eax,1
%else
    mov eax,0x100
%endif
    int 0x80
    jmp $
finish:
section .rodata
constant: times 48 db 7
%ifdef DATA
section .data
bytes: times DATA db 0xa5
section .bss
resb 8192
%endif
%ifndef LINUX
section .note.pavonis note alloc noexec nowrite align=4
dd 8,4,1
db "Pavonis",0
dd 1
%ifdef BSS
section .bss
area: resb 0x18000000
%endif
%endif
