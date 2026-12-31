# The pictures of Cat Lab OS, one behind the other in one section: ../../src/pi/art.S in the words of WebAssembly's assembler
    .section .rodata.art,"",@
    .globl art_cable
    .globl art_look
    .globl art_connect
    .globl art_end
art_cable:
    .incbin "cable.art"
    .size art_cable, .-art_cable
art_look:
    .incbin "look.art"
    .size art_look, .-art_look
art_connect:
    .incbin "connect.art"
    .size art_connect, .-art_connect
art_end:
    .int8 0
    .size art_end, 1
