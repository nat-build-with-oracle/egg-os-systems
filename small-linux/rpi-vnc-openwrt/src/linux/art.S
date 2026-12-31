// The pictures of Cat Lab OS, one behind the other, as tools/make-art.py packs them
    .section .rodata
#ifdef WIFI
    .global art_alone, art_end
art_alone:
    .incbin "alone.art"
#else
    .global art_cable, art_look, art_connect, art_end
art_cable:
    .incbin "cable.art"
art_look:
    .incbin "look.art"
art_connect:
    .incbin "connect.art"
#endif
art_end:
    .byte 0
    .section .note.GNU-stack, "", %progbits
