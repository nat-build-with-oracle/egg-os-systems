ENTRY(boot)
MEMORY { ram (rwx) : ORIGIN = 0x40200000, LENGTH = 200M }
SECTIONS
{
    .text : { KEEP(*(.text.boot)) *(.text*) *(.init) *(.fini) *(.rodata*) *(.eh_frame*) } > ram
    .init_array : { __init_array_start = .; KEEP(*(.init_array*)) __init_array_end = .; __preinit_array_start = .; __preinit_array_end = .;
                    __fini_array_start = .; KEEP(*(.fini_array*)) __fini_array_end = .; } > ram
    .data : { *(.data*) } > ram
    . = ALIGN(16);
    __bss_start = .; __bss_start__ = .;
    .bss : { *(.bss*) *(COMMON) } > ram
    . = ALIGN(16);
    __bss_end = .; __bss_end__ = .; _bss_end__ = .;
    end = .; _end = .; __end__ = .;
    __stack = ORIGIN(ram) + LENGTH(ram);
}
