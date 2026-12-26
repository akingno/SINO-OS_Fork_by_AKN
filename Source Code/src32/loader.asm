; BIOS services are confined to this real-mode loader.
bits 16
org 0
%define BASE 0x10000
%if BOOT_KERNEL_LIMIT + 0x11000 > 0x70000
    %error "Kernel exceeds bounce buffer boundary"
%endif
start:
    cli
    mov ax, cs
    mov ds, ax
    xor ax, ax
    mov ss, ax
    mov sp, 0x7c00
    sti
    cld
    mov [drive], dl
    mov si, message
    call print
    ; Collect up to 32 E820 entries in low memory.
    xor ax, ax
    mov es, ax
    mov word [es:0x4f00], 0
    mov di, 0x5000
    xor ebx, ebx
.e820:
    mov eax, 0xe820
    mov edx, 0x534d4150
    mov ecx, 24
    mov dword [es:di+20], 1
    int 0x15
    jc .map_done
    cmp eax, 0x534d4150
    jne .map_done
    cmp ecx, 20
    jb .map_done
    inc word [es:0x4f00]
    add di, 24
    cmp word [es:0x4f00], 32
    jae .map_done
    test ebx, ebx
    jnz .e820
.map_done:
    cmp word [es:0x4f00], 0
    je failure
    ; Read the build parameters from the unmodified MBR.
    xor ax, ax
    mov es, ax
    %define PARAM (0x7c00 + BOOT_PARAMS + 8)
    cmp dword [es:PARAM-8], 'SINO'
    jne failure
    cmp dword [es:PARAM-4], 'HD01'
    jne failure
    mov eax, [es:PARAM+4]
    test eax, eax
    jz failure
    cmp eax, BOOT_KERNEL_LIMIT
    ja failure
    mov ebx, [es:PARAM]
    cmp ebx, 1+BOOT_LOADER_BYTES/512
    jne failure
    mov edx, 0x11000
    call load
    xor ax, ax
    mov es, ax
    mov eax, [es:PARAM+12]
    test eax, eax
    jz failure
    test eax, 4095
    jnz failure
    cmp eax, BOOT_SYSTEM_LIMIT
    ja failure
    mov ebx, [es:PARAM+8]
    cmp ebx, BOOT_SYSTEM_START_SECTOR
    jne failure
    cmp ebx, [es:0x7c00+454]
    jne failure
    mov ecx, eax
    shr ecx, 9
    cmp ecx, [es:0x7c00+458]
    ja failure
    ; Require an E820 usable span covering the destination.
    mov edx, 0x200000
    mov ecx, eax
    add ecx, edx
    mov di, 0x5000
    mov bp, [es:0x4f00]
.range:
    cmp dword [es:di+16], 1
    jne .next
    cmp dword [es:di+4], 0
    jne .next
    cmp [es:di], edx
    ja .next
    cmp dword [es:di+12], 0
    jne .fits
    mov esi, [es:di]
    add esi, [es:di+8]
    jc .fits
    cmp esi, ecx
    jae .fits
.next:
    add di, 24
    dec bp
    jnz .range
    jmp failure
.fits:
    mov [es:BOOT_HANDOFF], edx
    mov [es:BOOT_HANDOFF+4], eax
    mov si, PARAM+16
    mov di, BOOT_HANDOFF+8
    mov cx, 8
    es rep movsw
    call load
    ; The native console uses standard 80x25 VGA text, with US keyboard input.
    mov ax, 0x0003
    int 0x10
    ; A20, flat GDT, then a 32-bit far jump into the native kernel.
    cli
    in al, 0x92
    or al, 2
    and al, 0xfe
    out 0x92, al
    lgdt [gdt_pointer]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:0x11000
; EBX = first sector, EAX = byte length, EDX = destination.
; Stage up to 64 sectors below 1 MiB and use the BIOS block move service.
load:
    mov [dap_lba], ebx
    mov [destination], edx
    add eax, 511
    shr eax, 9
    mov [remaining], eax
.more:
    mov eax, [remaining]
    cmp eax, 64
    jbe .tail
    mov ax, 64
.tail:
    mov [chunk], ax
    mov byte [retries], 3
.retry:
    mov ax, [chunk]
    mov [dap+2], ax
    mov si, dap
    mov dl, [drive]
    mov ah, 0x42
    int 0x13
    jc .reset
    mov ax, [chunk]
    cmp [dap+2], ax
    je .copy
.reset:
    xor ax, ax
    mov dl, [drive]
    int 0x13
    dec byte [retries]
    jnz .retry
    jmp failure
.copy:
    mov eax, [destination]
    mov [move_table+26], ax
    shr eax, 16
    mov [move_table+28], al
    mov [move_table+31], ah
    push cs
    pop es
    mov si, move_table
    mov cx, [chunk]
    shl cx, 8
    mov ax, 0x8700
    int 0x15
    jc failure
    push cs
    pop ds
    movzx eax, word [chunk]
    add [dap_lba], eax
    sub [remaining], eax
    jz .done
    shl eax, 9
    add [destination], eax
    jmp .more
.done:
    ret
failure:
    push cs
    pop ds
    mov si, failed
    call print
    cli
.halt:
    hlt
    jmp .halt
print:
    lodsb
    test al, al
    jz .done
    out 0xe9, al
    mov ah, 0x0e
    mov bx, 7
    int 0x10
    jmp print
.done:
    ret
align 8
gdt:
    dq 0
    dq 0x00cf9a000000ffff     ; 4 GB, D=1, kernel code
    dq 0x00cf92000000ffff     ; 4 GB, kernel data
gdt_end:
gdt_pointer:
    dw gdt_end-gdt-1
    dd BASE+gdt
align 8
move_table:
    dq 0, 0
    dw 0xffff, 0
    db 7, 0x93, 0, 0       ; source 00070000
    dw 0xffff, 0
    db 0x20, 0x93, 0, 0    ; destination 00200000, advanced per batch
    dq 0, 0
drive db 0
retries db 0
chunk dw 0
remaining dd 0
destination dd 0
message db 'Loading SINO 0.10 32-bit kernel and SINO SH...', 13, 10, 0
failed db 'SINO loader failed: disk read or memory range error.', 13, 10, 0
align 4
dap db 16,0
dw 0,0,0x7000
dap_lba dd 0,0
times BOOT_LOADER_BYTES-($-$$) db 0
