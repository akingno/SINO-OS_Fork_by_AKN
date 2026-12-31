bits 32
; Linked on opposite sides of all Clang objects. LLD sorts dollar suffixes
; after the ordinary .text contributions, including selected COMDATs.
%ifdef LAST
section .text$zzz code align=1
global ___text_end
___text_end:
section .bss align=1
global ___bss_end
___bss_end:
%else
section .bss align=4
global ___bss_start
%if PADDING
    resb PADDING
%endif
___bss_start:
%endif
