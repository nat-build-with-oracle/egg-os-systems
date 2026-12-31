// The exceptions as start.S has them, but for the interrupt: clock_rang asks the program to stop, and the program goes on until it looks
	.macro	before at				// what stood at this place of the table
	ldr	x4, =clock_before
	ldr	x4, [x4]
	add	x4, x4, #\at
	br	x4
	.balign	128
	.endm

	.text
	.balign	2048
	.globl	clock_vectors
clock_vectors:
	.irp	at, 0x000, 0x080, 0x100, 0x180, 0x200
	before	\at
	.endr
	sub	sp, sp, #160
	stp	x0, x1, [sp]
	stp	x2, x3, [sp, #16]
	stp	x4, x5, [sp, #32]
	stp	x6, x7, [sp, #48]
	stp	x8, x9, [sp, #64]
	stp	x10, x11, [sp, #80]
	stp	x12, x13, [sp, #96]
	stp	x14, x15, [sp, #112]
	stp	x16, x17, [sp, #128]
	stp	x18, x30, [sp, #144]
	b	1f
	.balign	128
	.irp	at, 0x300, 0x380, 0x400, 0x480, 0x500, 0x580, 0x600, 0x680, 0x700, 0x780
	before	\at
	.endr
1:	bl	clock_rang
	ldp	x0, x1, [sp]
	ldp	x2, x3, [sp, #16]
	ldp	x4, x5, [sp, #32]
	ldp	x6, x7, [sp, #48]
	ldp	x8, x9, [sp, #64]
	ldp	x10, x11, [sp, #80]
	ldp	x12, x13, [sp, #96]
	ldp	x14, x15, [sp, #112]
	ldp	x16, x17, [sp, #128]
	ldp	x18, x30, [sp, #144]
	add	sp, sp, #160
	eret
