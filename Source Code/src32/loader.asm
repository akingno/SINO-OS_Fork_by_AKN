; BIOS services are confined to this real-mode loader.
bits 16
org 0
%define BASE 0x10000
%if BOOT_KERNEL_LIMIT + 0x11000 > 0x70000
    %error "Kernel exceeds bounce buffer boundary"
%endif
%macro serial_mark 1
%if PAVONIS_SERIAL_LOG
    pushf
    pushad
    push ds
    push cs
    pop ds
    cld
    mov si, %1
    call serial_print
    pop ds
    popad
    popf
%endif
%endmacro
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
%if PAVONIS_SERIAL_LOG
    mov dx, 0x3fb
    mov al, 3
    out dx, al
    mov dx, 0x3f9
    xor al, al
    out dx, al
    mov dx, 0x3fb
    mov al, 0x83
    out dx, al
    mov dx, 0x3f8
    mov al, 1
    out dx, al
    inc dx
    xor al, al
    out dx, al
    inc dx
    mov al, 7
    out dx, al
    inc dx
    mov al, 3
    out dx, al
    inc dx
    out dx, al
    serial_mark serial_enter
%endif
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
    jne map_error
    cmp ecx, 20
    jb map_error
    cmp ecx, 24
    jae .attributes
    mov dword [es:di+20], 1
.attributes:
    mov eax, [es:di+8]
    or eax, [es:di+12]
    jz .continue
    inc word [es:0x4f00]
    add di, 24
.continue:
    test ebx, ebx
    jz .map_done
    cmp word [es:0x4f00], 32
    jae map_error
    jmp .e820
.map_done:
    cmp word [es:0x4f00], 0
    je failure
    serial_mark serial_map
    ; Read the build parameters from the unmodified MBR.
    xor ax, ax
    mov es, ax
    %define PARAM (0x7c00 + BOOT_PARAMS + 8)
    cmp dword [es:PARAM-8], 'PAVO'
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
    mov ebx, [es:PARAM+8]
    cmp ebx, BOOT_SYSTEM_START_SECTOR
    jne failure
    cmp ebx, [es:0x7c00+454]
    jne failure
    mov ecx, eax
    shr ecx, 9
    cmp ecx, [es:0x7c00+458]
    ja failure
    mov [es:BOOT_HANDOFF+4], eax
    mov si, PARAM+16
    mov di, BOOT_HANDOFF+8
    mov cx, 8
    es rep movsw
    mov dword [es:BOOT_HANDOFF], 0
    mov dword [es:BOOT_HANDOFF+24], -1

%if !PAVONIS_RAM_ONLY
    ; Poll only legacy ATA ports. Multiple matching clones are ambiguous.
    xor bp, bp
.scan:
    call match_ata
    jc .next_drive
    cmp dword [es:BOOT_HANDOFF+24], -1
    jne .fallback
    mov [es:BOOT_HANDOFF+24], bp
    mov word [es:BOOT_HANDOFF+26], 0
.next_drive:
    inc bp
    cmp bp, 4
    jb .scan
    cmp dword [es:BOOT_HANDOFF+24], -1
    jne .ready
.fallback:
%endif
    mov dword [es:BOOT_HANDOFF+24], -1
    ; Search downwards for a page-aligned usable range, respecting
    ; overlapping reserved E820 entries even when the table is unsorted.
    mov ebx, BOOT_DIRECT_END
.retry_range:
    xor edx, edx
    mov di, 0x5000
    mov bp, [es:0x4f00]
.range:
    test byte [es:di+20], 1
    jz .next
    cmp dword [es:di+16], 1
    jne .next
    call clipped_end
    and eax, -4096
    sub eax, [es:BOOT_HANDOFF+4]
    jc .next
    cmp eax, BOOT_POOL_BASE
    jb .next
    cmp eax, [es:di]
    jb .next
    cmp eax, edx
    jbe .next
    mov edx, eax
.next:
    add di, 24
    dec bp
    jnz .range
    test edx, edx
    jz no_memory
    mov ebx, edx
    add ebx, [es:BOOT_HANDOFF+4]
    mov di, 0x5000
    mov bp, [es:0x4f00]
.check:
    test byte [es:di+20], 1
    jz .advance
    cmp dword [es:di+16], 1
    je .advance
    cmp [es:di], ebx
    jae .advance
    call clipped_end
    cmp eax, edx
    jbe .advance
    mov ebx, [es:di]
    jmp .retry_range
.advance:
    add di, 24
    dec bp
    jnz .check
    mov [es:BOOT_HANDOFF], edx
    mov eax, [es:BOOT_HANDOFF+4]
    mov ebx, [es:PARAM+8]
    call load
.ready:
    serial_mark serial_load
    ; The native console uses standard 80x25 VGA text, with US keyboard input.
    mov ax, 0x0003
    int 0x10
    ; A20, flat GDT, then a 32-bit far jump into the native kernel.
    cli
    in al, 0x92
    or al, 2
    and al, 0xfe
    out 0x92, al
    serial_mark serial_jump
    lgdt [gdt_pointer]
    mov eax, cr0
    or eax, 1
    mov cr0, eax
    jmp dword 0x08:0x11000
clipped_end:
    xor eax, eax
    cmp dword [es:di+4], 0
    jne .done
    mov eax, ebx
    cmp dword [es:di+12], 0
    jne .done
    mov eax, [es:di]
    add eax, [es:di+8]
    jc .clip
    cmp eax, ebx
    jbe .done
.clip:
    mov eax, ebx
.done:
    ret

%if !PAVONIS_RAM_ONLY
; BP = IDE index. Compare all 512 bytes without changing the BIOS MBR.
; Use IDENTIFY before READ so ATAPI and non-512-byte media fall back.
match_ata:
    mov bx, 0x1f0
    test bp, 2
    jz .bus
    mov bx, 0x170
.bus:
    mov dx, bx
    add dx, 0x206
    mov al, 2
    out dx, al
    mov dx, bx
    add dx, 6
    mov ax, bp
    and al, 1
    shl al, 4
    or al, 0xe0
    out dx, al
    inc dx
    in al, dx
    in al, dx
    in al, dx
    in al, dx
    test al, 0x88
    jnz .miss
    mov al, 0xec
    call .issue
    jc .miss
    mov ax, [es:0x6000+212]
    and ax, 0xd000
    cmp ax, 0x5000
    je .miss
    mov dx, bx
    add dx, 2
    mov al, 1
    out dx, al
    xor al, al
    inc dx
    out dx, al
    inc dx
    out dx, al
    inc dx
    out dx, al
    mov al, 0x20
    call .issue
    jc .miss
    mov si, 0x6000
    mov di, 0x7c00
    mov cx, 256
    es repe cmpsw
    jne .miss
    clc
    jmp .restore
.miss:
    stc
.restore:
    pushf
    mov dx, bx
    add dx, 0x206
    xor al, al
    out dx, al
    popf
    ret
.issue:
    mov dx, bx
    add dx, 7
    out dx, al
    mov ecx, 0x10000
.poll:
    in al, dx
    test al, al
    jz .error
    cmp al, 0xff
    je .error
    test al, 0x80
    jnz .wait
    test al, 0x21
    jnz .error
    test al, 8
    jnz .read
.wait:
    dec ecx
    jnz .poll
.error:
    stc
    ret
.read:
    mov dx, bx
    mov di, 0x6000
    mov cx, 256
    rep insw
    add dx, 7
    in al, dx
    test al, 0x21
    jnz .error
    clc
    ret

%endif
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
    mov [last_status], ah
    xor ax, ax
    mov dl, [drive]
    int 0x13
    dec byte [retries]
    jnz .retry
    mov si, read_error
    jmp io_error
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
    push cs
    pop ds
    jnc .moved
    mov [last_status], ah
    mov si, copy_error
    jmp io_error
.moved:
    movzx eax, word [chunk]
    add [dap_lba], eax
    sub [remaining], eax
    jz .done
    shl eax, 9
    add [destination], eax
    jmp .more
.done:
    ret
; Format a fixed-size failure record before touching the display or UART.
hex_field:
    mov bx, digits
.next:
    rol eax, 4
    push eax
    and al, 15
    xlat
    mov [di], al
    inc di
    pop eax
    loop .next
    ret
io_error:
    movzx eax, byte [last_status]
    shl eax, 24
    mov di, status_hex
    mov cx, 2
    call hex_field
    mov eax, [dap_lba]
    mov di, lba_hex
    mov cx, 8
    call hex_field
    movzx eax, word [chunk]
    shl eax, 24
    mov di, count_hex
    mov cx, 2
    call hex_field
    mov al, '3'
    sub al, [retries]
    mov [retry_digit], al
    serial_mark si
    call print
    mov si, detail
    jmp stop_boot
map_error:
    mov si, map_failed
    jmp stop_boot
no_memory:
    mov eax, [es:BOOT_HANDOFF+4]
    mov di, required_hex
    mov cx, 8
    call hex_field
    mov si, exhausted
    jmp stop_boot
failure:
    push cs
    pop ds
    mov si, failed
stop_boot:
    serial_mark si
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
%if PAVONIS_SERIAL_LOG
serial_enter db 10,'LDR ENTER',10,0
serial_map db 'LDR MAP',10,0
serial_load db 'LDR LOAD',10,0
serial_jump db 'LDR JUMP',10,0
serial_disabled db 0
serial_print:
    cmp byte [serial_disabled], 0
    jne .done
.next:
    lodsb
    mov bl, al
    mov bh, 0x20
    test bl, bl
    jnz .wait
    mov bh, 0x40             ; drain before resetting the FIFO in C++
.wait:
    mov dx, 0x3fd
    mov cx, 0xffff
.poll:
    in al, dx
    cmp al, 0xff
    je .disable
    test al, bh
    jnz .ready
    loop .poll
.disable:
    mov byte [serial_disabled], 1
    ret
.ready:
    test bl, bl
    jz .done
    mov dx, 0x3f8
    mov al, bl
    out dx, al
    jmp .next
.done:
    ret
%endif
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
    db 0x20, 0x93, 0, 0    ; destination set at runtime, advanced per batch
    dq 0, 0
drive db 0
retries db 0
chunk dw 0
remaining dd 0
destination dd 0
message db 'Loading PAVONIS ', PAVONIS_VERSION, ' 32-bit kernel and PavoShell...', 13, 10, 0
digits db '0123456789ABCDEF'
last_status db 0
read_error db 'PAVONIS loader failed: disk read',0
copy_error db 'PAVONIS loader failed: BIOS copy',0
detail db ' AH=0x'
status_hex db '00 LBA=0x'
lba_hex db '00000000 sectors=0x'
count_hex db '00 resets='
retry_digit db '0',13,10,0
map_failed db 'PAVONIS loader failed: incomplete E820 map.',13,10,0
exhausted db 'PAVONIS loader failed: insufficient direct memory for system volume. bytes=0x'
required_hex db '00000000',13,10,0
failed db 'PAVONIS loader failed: disk read or memory range error.', 13, 10, 0
align 4
dap db 16,0
dw 0,0,0x7000
dap_lba dd 0,0
times BOOT_LOADER_BYTES-4-($-$$) db 0
%if PAVONIS_RAM_ONLY
db 'RAM1'
%else
db 'AUT1'
%endif
