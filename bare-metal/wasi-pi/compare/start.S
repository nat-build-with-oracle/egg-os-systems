// The first instructions on QEMU's machine "virt": memory that behaves like memory (caches, unaligned access), the vector unit, a stack. And a word if the engine crashes
	.section .text.start, "ax"
	.globl	_start
_start:
	ldr	x0, =stack_top
	mov	sp, x0
	mov	x0, #(3 << 20)			// floating point and vectors
	msr	cpacr_el1, x0
	ldr	x0, =vectors
	msr	vbar_el1, x0
	mov	x0, #0x04ff			// 0: normal memory, 1: devices
	msr	mair_el1, x0
	ldr	x0, =0x00803520			// 32 bits of address, 4 KB, write-back, inner shareable, nothing above
	msr	tcr_el1, x0
	ldr	x0, =table
	msr	ttbr0_el1, x0
	dsb	sy
	tlbi	vmalle1
	dsb	sy
	isb
	mrs	x0, sctlr_el1
	ldr	x1, =0x1005			// MMU, both caches
	orr	x0, x0, x1
	msr	sctlr_el1, x0
	isb
	ldr	x0, =bss_start
	ldr	x1, =bss_end
1:	cmp	x0, x1
	b.hs	2f
	stp	xzr, xzr, [x0], #16
	b	1b
2:	mov	x29, #0
	mov	x30, #0
	bl	main
	bl	outside_exit

// outside(operation, parameters): Arm's semihosting, the way to the computer outside
	.globl	outside
outside:
	hlt	#0xf000
	ret

	.balign	2048
vectors:
	.rept	16
	mrs	x0, esr_el1
	mrs	x1, elr_el1
	mrs	x2, far_el1
	mov	x3, sp
	ldr	x4, =crash_stack_top
	mov	sp, x4
	b	crashed
	.balign	128
	.endr

	.section .rodata
	.balign	4096
table:	.quad	0x00000000 | (1 << 10) | (1 << 2) | 1 | (3 << 53)
	.quad	0x40000000 | (1 << 10) | (3 << 8) | 1
	.quad	0x80000000 | (1 << 10) | (3 << 8) | 1
	.quad	0xc0000000 | (1 << 10) | (3 << 8) | 1

	.bss
	.balign	16
	.space	65536
crash_stack_top:
