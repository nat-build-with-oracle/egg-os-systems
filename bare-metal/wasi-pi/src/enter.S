// Into the program and out of it again. Everything on core 1 that C cannot say

	.text
	.globl	core1_begin
core1_begin:					// from the loop of the firmware (armstub8), where it has waited since power-on: EL2, no MMU, no caches
	msr	daifset, #0xf
	mrs	x0, CurrentEL
	cmp	x0, #8
	b.ne	1f
	mrs	x0, cnthctl_el2			// EL1 may read the counter, and it is the same one everywhere
	orr	x0, x0, #3
	msr	cnthctl_el2, x0
	msr	cntvoff_el2, xzr
	mrs	x0, midr_el1
	msr	vpidr_el2, x0
	mrs	x0, mpidr_el1
	msr	vmpidr_el2, x0
	mov	x0, #0x33ff			// nothing is caught at EL2
	msr	cptr_el2, x0
	msr	hstr_el2, xzr
	mov	x0, #(1 << 31)			// EL1 has 64 bits
	msr	hcr_el2, x0
	ldr	x0, =0x30d00800
	msr	sctlr_el1, x0
	mov	x0, #0x3c5			// EL1 with its own stack, no interrupts
	msr	spsr_el2, x0
	adr	x0, 1f
	msr	elr_el2, x0
	eret
1:	ldr	x9, =core1
	ldp	x0, x1, [x9]
	ldp	x2, x3, [x9, #16]
	ldr	x4, [x9, #32]
	msr	mair_el1, x0
	msr	tcr_el1, x1
	msr	ttbr0_el1, x2
	msr	vbar_el1, x3
	mov	x0, #(3 << 20)			// numbers with a point, on both sides
	msr	cpacr_el1, x0
	mov	x0, #3				// the program may read the counter
	msr	cntkctl_el1, x0
	isb
	tlbi	vmalle1
	ic	iallu
	dsb	nsh
	isb
	// Caches and MMU on. The stack has to be aligned (SA, SA0); EL0 may clear a line of the cache (DZE), ask for its size (UCT) and wait for an event (nTWE);
	// what can be written is never executed (WXN)
	ldr	x0, =(0x30d00800 | 1 << 0 | 1 << 2 | 1 << 3 | 1 << 4 | 1 << 12 | 1 << 14 | 1 << 15 | 1 << 18 | 1 << 19)
	msr	sctlr_el1, x0
	isb
	mov	sp, x4
	mov	x29, xzr
	b	core1_main

	.globl	core1_enter
core1_enter:					// unsigned core1_enter(struct frame *f)
	stp	x29, x30, [sp, #-112]!
	stp	x19, x20, [sp, #16]
	stp	x21, x22, [sp, #32]
	stp	x23, x24, [sp, #48]
	stp	x25, x26, [sp, #64]
	stp	x27, x28, [sp, #80]
	str	x0, [sp, #96]
	ldp	x1, x2, [x0, #256]
	msr	elr_el1, x1
	msr	spsr_el1, x2
	ldp	x30, x1, [x0, #240]
	msr	sp_el0, x1
	ldp	x28, x29, [x0, #224]
	ldp	x26, x27, [x0, #208]
	ldp	x24, x25, [x0, #192]
	ldp	x22, x23, [x0, #176]
	ldp	x20, x21, [x0, #160]
	ldp	x18, x19, [x0, #144]
	ldp	x16, x17, [x0, #128]
	ldp	x14, x15, [x0, #112]
	ldp	x12, x13, [x0, #96]
	ldp	x10, x11, [x0, #80]
	ldp	x8, x9, [x0, #64]
	ldp	x6, x7, [x0, #48]
	ldp	x4, x5, [x0, #32]
	ldp	x2, x3, [x0, #16]
	ldp	x0, x1, [x0]
	eret

left:						// x0 and x1 are on the stack; x0 says why
	ldr	x1, [sp, #16 + 96]
	stp	x2, x3, [x1, #16]
	stp	x4, x5, [x1, #32]
	stp	x6, x7, [x1, #48]
	stp	x8, x9, [x1, #64]
	stp	x10, x11, [x1, #80]
	stp	x12, x13, [x1, #96]
	stp	x14, x15, [x1, #112]
	stp	x16, x17, [x1, #128]
	stp	x18, x19, [x1, #144]
	stp	x20, x21, [x1, #160]
	stp	x22, x23, [x1, #176]
	stp	x24, x25, [x1, #192]
	stp	x26, x27, [x1, #208]
	stp	x28, x29, [x1, #224]
	ldp	x2, x3, [sp], #16
	stp	x2, x3, [x1]
	mrs	x2, sp_el0
	stp	x30, x2, [x1, #240]
	mrs	x2, elr_el1
	mrs	x3, spsr_el1
	stp	x2, x3, [x1, #256]
	mrs	x2, esr_el1
	mrs	x3, far_el1
	stp	x2, x3, [x1, #272]
	ldp	x19, x20, [sp, #16]
	ldp	x21, x22, [sp, #32]
	ldp	x23, x24, [sp, #48]
	ldp	x25, x26, [sp, #64]
	ldp	x27, x28, [sp, #80]
	ldp	x29, x30, [sp], #112
	ret

	.globl	core1_forget
core1_forget:
	.irp	n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
	movi	v\n\().2d, #0
	.endr
	msr	fpcr, xzr
	msr	fpsr, xzr
	msr	tpidr_el0, xzr
	msr	tpidrro_el0, xzr
	ret

	.macro	from_program why
	.balign	128
	stp	x0, x1, [sp, #-16]!
	mov	x0, #\why
	b	left
	.endm
	.macro	broken				// these few lines themselves are wrong. Core 0 sees that nothing comes back, and starts the board again
	.balign	128
	mrs	x0, esr_el1
	mrs	x1, elr_el1
	mrs	x2, far_el1
	b	.
	.endm

	.balign	2048
	.globl	core1_vectors
core1_vectors:
	.rept	8
	broken
	.endr
	from_program 0				// an instruction: a call, or something that is not allowed
	from_program 1				// an interrupt
	from_program 1
	from_program 2				// an answer of the memory that came late
	.rept	4				// EL0 with 32 bits: there is no way to get there
	broken
	.endr
