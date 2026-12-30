OUTPUT_FORMAT(elf32-i386)
ENTRY(user_start)
PHDRS {
 note PT_NOTE FLAGS(4);
 rx PT_LOAD FLAGS(5);
 rw PT_LOAD FLAGS(6);
}
SECTIONS {
 .note.pavonis 0x3ffff100 : { *(.note.pavonis) } :note
 .text 0x40000000 : { *(.start) *(.text*) } :rx
 .rodata : { *(.rodata*) } :rx
 /* Keep the RW boundary even when LLD omits an empty .data section. */
 . = ALIGN(4096);
 .data : { *(.data*) } :rw
 .bss : { *(.bss*) *(COMMON) } :rw
 /DISCARD/ : { *(.comment) *(.note.GNU-stack) }
}
