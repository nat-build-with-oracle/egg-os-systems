// The program's side, as a file in the kernel
	.section .rodata.side, "a"
	.balign	65536
	.globl	side_image
side_image:
	.incbin	"side.bin"
	.balign	4096
