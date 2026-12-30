section .note.pavonis note alloc noexec nowrite align=4
dd owner_end-owner,4,1
owner: db "Pavonis",0
owner_end:
align 4, db 0
dd 1
