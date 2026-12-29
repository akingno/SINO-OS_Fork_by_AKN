bits 16
org 0x7c00
; Leave the BIOS copy intact for disk identification. Scratch lives below it.
jmp 0:start
start:
    cli
    xor ax, ax
    mov ds, ax
    mov es, ax
    mov ss, ax
    mov sp, 0x7c00
    sti
    cld
    mov [0x4f0c], dl
    mov bx, 0x55aa
    mov ah, 0x41
    int 0x13
    jc fail
    cmp bx, 0xaa55
    jne fail
    test cl, 1
    jz fail
    mov byte [0x4f0d], 3
.retry:
    xor ax, ax
    mov es, ax
    mov si, packet
    mov di, 0x4f10
    mov cx, 8
    rep movsw
    mov si, 0x4f10
    mov dl, [0x4f0c]
    mov ah, 0x42
    int 0x13
    jc .reset
    cmp word [0x4f12], BOOT_LOADER_BYTES/512
    jne .reset
    mov dl, [0x4f0c]
    jmp 0x1000:0
.reset:
    mov dl, [0x4f0c]
    xor ax, ax
    int 0x13
    dec byte [0x4f0d]
    jnz .retry
fail:
    mov si, error
.print:
    lodsb
    test al, al
    jz .halt
    out 0xe9, al
    mov ah, 0x0e
    mov bx, 7
    int 0x10
    jmp .print
.halt:
    cli
    hlt
    jmp .halt
error db 'PAVONIS: BIOS LBA loader read failed.',0
align 4
packet db 16,0
    dw BOOT_LOADER_BYTES/512,0,0x1000
    dq 1
times BOOT_PARAMS-($-$$) db 0
db 'PAVOHD01'
; kernel LBA, bytes, system LBA, bytes, UUID
times 32 db 0
times 440-($-$$) db 0
times 70 db 0
dw 0xaa55
