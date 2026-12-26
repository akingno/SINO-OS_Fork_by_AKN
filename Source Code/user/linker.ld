OUTPUT_FORMAT(pei-i386)
ENTRY(_user_start)
SECTIONS {
 . = 0x40000000;
 .text : { LONG(0x31584e53); LONG(2); LONG(0); LONG(0); LONG(0); LONG(0); LONG(0); LONG(0); *(.start) *(.text*) *(.rdata*) *(.rodata*) }
 . = ALIGN(4096);
 ___user_data = .;
 .data : { LONG(0); *(.data*) }
 .bss : { *(.bss*) *(COMMON) }
 ___user_end = .;
 /* Keep non-loadable DWARF above the PE base and outside the SNX. */
 .debug_loc ALIGN(4096) : { *(.debug_loc*) }
 .debug_str ALIGN(4096) : { *(.debug_str*) }
 .debug_line ALIGN(4096) : { *(.debug_line*) }
 .debug_info ALIGN(4096) : { *(.debug_info*) }
 .debug_abbrev ALIGN(4096) : { *(.debug_abbrev*) }
 .debug_frame ALIGN(4096) : { *(.debug_frame*) }
 .debug_aranges ALIGN(4096) : { *(.debug_aranges*) }
 .debug_ranges ALIGN(4096) : { *(.debug_ranges*) }
 /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.drectve*) *(.idata*) *(.reloc*) }
}
