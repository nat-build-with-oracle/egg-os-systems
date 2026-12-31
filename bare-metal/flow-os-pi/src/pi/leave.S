// From one system to the next without the power switch: what update.cpp cannot say in C++, because from the first lines on there is no memory that
// keeps what was written, no stack, and in the end no system. All of it is as the firmware has it at a start: every core at EL2, caches and MMU off.

	.text

// Circle tells only core 0 what to do when somebody wants to go back to EL2 (startup64.S). Here the others learn it, too: the linker sends them this way
	.globl	__wrap__start_secondary
__wrap__start_secondary:
	mrs	x0, CurrentEL
	cmp	x0, #8
	b.ne	1f
	ldr	x0, =VectorTable
	msr	vbar_el2, x0
1:	b	__real__start_secondary

// leave(x0: where to go on, at EL2 and in memory that nobody writes over; x1: the new kernel, x2: its length, x3: the device tree or 0). Interrupts are off
	.globl	leave
leave:
	msr	daifset, #0xf
	mov	x9, x0
	mov	x10, x1
	mov	x11, x2
	mov	x12, x3
	msr	cntv_ctl_el0, xzr
	msr	cntp_ctl_el0, xzr
	msr	fpcr, xzr
	mrs	x0, sctlr_el1
	mov	x1, #0x1005			// I, C and M: the caches and the MMU
	bic	x0, x0, x1
	msr	sctlr_el1, x0
	isb

	// All that waits in the caches goes into the memory, level by level, and nothing stays. In registers only
	dsb	sy
	mrs	x0, clidr_el1
	ubfx	x3, x0, #24, #3			// so many levels
	lsl	x3, x3, #1
	mov	x13, #0				// twice the level
	cbz	x3, 5f
1:	add	x2, x13, x13, lsr #1
	lsr	x1, x0, x2
	and	x1, x1, #7
	cmp	x1, #2				// below: this level has no cache for data
	b.lt	4f
	msr	csselr_el1, x13
	isb
	mrs	x1, ccsidr_el1
	and	x2, x1, #7
	add	x2, x2, #4			// a line has 2^x2 bytes
	ubfx	x4, x1, #3, #10			// the last way
	clz	w5, w4				// where its number belongs
	ubfx	x7, x1, #13, #15		// the last set
2:	mov	x8, x4
3:	lsl	x6, x8, x5
	orr	x14, x13, x6
	lsl	x6, x7, x2
	orr	x14, x14, x6
	dc	cisw, x14
	subs	x8, x8, #1
	b.ge	3b
	subs	x7, x7, #1
	b.ge	2b
4:	add	x13, x13, #2
	cmp	x3, x13
	b.gt	1b
5:	msr	csselr_el1, xzr
	dsb	sy
	tlbi	vmalle1
	ic	iallu
	dsb	sy
	isb
	hvc	#0				// Circle's answer to it: go on in the next line, at EL2
	br	x9

// This piece gets copied into the first 512 KB, where no kernel lies. Cores 1 to 3 wait here as in the firmware's own piece (armstub8.S), until the new
// system writes into the table at 0xd8 where they shall begin
	.balign	8
	.globl	leave_piece, leave_jump, leave_parked, leave_piece_end
leave_piece:
	mrs	x6, mpidr_el1
	and	x6, x6, #3
	adr	x5, leave_parked
	mov	w4, #1
	str	w4, [x5, x6, lsl #2]
	dsb	sy
	sev
	mov	x5, #0xd8
1:	wfe
	ldr	x4, [x5, x6, lsl #3]
	cbz	x4, 1b
	mov	x0, #0
	mov	x1, #0
	mov	x2, #0
	mov	x3, #0
	br	x4

leave_jump:					// core 0: the new one over the old one
	mov	x5, #0x80000
	add	x7, x10, x11
2:	ldp	x0, x1, [x10], #16
	stp	x0, x1, [x5], #16
	cmp	x10, x7
	b.lo	2b
	dsb	sy
	mov	x5, #0x80000			// if a cache has read something of the old one meanwhile
	add	x7, x5, x11
3:	dc	ivac, x5
	add	x5, x5, #64
	cmp	x5, x7
	b.lo	3b
	dsb	sy
	ic	ialluis
	dsb	sy
	isb
	mov	x0, x12
	mov	x1, #0
	mov	x2, #0
	mov	x3, #0
	mov	x5, #0x80000
	br	x5

	.balign	8
leave_parked:
	.word	0, 0, 0, 0
leave_piece_end:
