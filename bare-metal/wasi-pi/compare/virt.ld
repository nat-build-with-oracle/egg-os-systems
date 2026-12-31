ENTRY(_start)
SECTIONS
{
	. = 0x40200000;
	.text : { KEEP(*(.text.start)) *(.text .text.* .gnu.linkonce.t.*) }
	.rodata : { *(.rodata .rodata.* .gnu.linkonce.r.*) }
	.eh_frame : { *(.eh_frame .eh_frame.* .gcc_except_table .gcc_except_table.*) }
	.init_array : { *(.preinit_array .init_array .init_array.* .fini_array .fini_array.*) }
	.data : ALIGN(16) { *(.data .data.* .got .got.plt .tdata .tdata.*) }
	.bss : ALIGN(16) { bss_start = .; *(.bss .bss.* .tbss .tbss.* COMMON) . = ALIGN(16); bss_end = .; }
	. = ALIGN(4096);
	heap_start = .;
	heap_end = 0x7e000000;
	stack_top = 0x7fff0000;
}
