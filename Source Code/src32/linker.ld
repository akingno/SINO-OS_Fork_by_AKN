OUTPUT_FORMAT(pei-i386)
ENTRY(_start)
SECTIONS
{
  . = 0x11000;
  .text : { *(.start) *(.text*) ___text_end = .; }
  .rdata : { *(.rdata*) *(.rodata*) }
  .data : { *(.data*) }
  .bss 0x100000 : {
    ___bss_start = .;
    *(.bss*) *(COMMON)
    ___bss_end = .;
  }
  /* Keep serial-build DWARF in the PE symbol file, outside the flat kernel. */
  .debug_aranges  BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_aranges) }
  .debug_info     BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_info) }
  .debug_abbrev   BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_abbrev) }
  .debug_line     BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_line) }
  .debug_line_str BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_line_str) }
  .debug_str      BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_str) }
  .debug_frame    BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_frame) }
  .debug_rnglists BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_rnglists) }
  .debug_ranges   BLOCK(__section_alignment__) (NOLOAD) : { *(.debug_ranges) }
  /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.drectve*) *(.idata*) *(.reloc*) }
}
