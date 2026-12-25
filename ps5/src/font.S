    .section .rodata
    .globl font_data
    .globl font_data_end
    .p2align 6
font_data:
    .incbin "assets/font.bin"
font_data_end:
    .byte 0
    .section .note.GNU-stack,"",@progbits
