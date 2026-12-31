// The loader that goes onto the card, as it was proven: tools/LOADER has its SHA-256, and ../build checks it
    .section .rodata
    .balign 8
    .globl new_loader, new_loader_end
new_loader:
    .incbin "new-loader.img"
new_loader_end:
    .balign 8
