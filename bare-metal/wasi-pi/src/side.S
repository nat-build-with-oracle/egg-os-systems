// Where the program's side begins. The kernel reads the first lines
	.section .begin, "ax"
	.globl	side_begin
	.quad	side_text_end			// the code ends here, and after it come the constants
	.quad	side_data			// this is copied for each program,
	.quad	side_data_end
	.quad	side_end			// and up to here there are zeros
side_begin:
	mov	x29, xzr
	mov	x30, xzr
	b	side_main
