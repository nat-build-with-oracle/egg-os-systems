/* The program's side: a small program of its own, for core 1 without privileges. It lies in the kernel as a file does */
ENTRY(side_begin)
SECTIONS
{
	. = 0x400000;				/* SIDE_AT */
	.text : { KEEP(*(.begin)) *(.text .text.*) . = ALIGN(4096); }
	side_text_end = .;
	.rodata : { *(.rodata .rodata.*) *(.eh_frame .eh_frame.*) *(.gcc_except_table .gcc_except_table.*) *(.data.rel.ro .data.rel.ro.*) *(.got .got.*) . = ALIGN(4096); }
	side_data = .;
	.data : { *(.data .data.*) . = ALIGN(4096); }
	side_data_end = .;
	.bss (NOLOAD) : { *(.bss .bss.*) *(COMMON) . = ALIGN(4096); }
	side_end = .;
	/DISCARD/ : { *(.init_array .fini_array .ARM.exidx* .comment .note.*) }
}
