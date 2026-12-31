// The first instructions of a test program on QEMU's "virt" board, without any system: floating point, caches and memory as the kernel has them
// (normal, cached, unaligned access allowed). Then newlib's own _start; it talks to the computer by semihosting.
    .section .text.boot, "ax"
    .global boot
boot:
    mov x0, #3 << 20
    msr cpacr_el1, x0
    mov x0, #1 << 24                        // tiny numbers are 0, as src/pi/cores.cpp has it
    msr fpcr, x0
    mov x0, #0xff00                         // attribute 0: devices, attribute 1: normal memory, cached
    msr mair_el1, x0
    ldr x0, =0x0000000280803519             // 39 bits of address, 4 KB, cached, inner shareable; no upper half
    msr tcr_el1, x0
    adr x0, table
    msr ttbr0_el1, x0
    dsb ish
    isb
    mrs x0, sctlr_el1
    ldr x1, =0x1005                         // MMU, data and instruction cache
    orr x0, x0, x1
    bic x0, x0, #2                          // no alignment check
    msr sctlr_el1, x0
    isb
    b _start

    .global _init, _fini                    // newlib asks for them
_init:
_fini:
    ret

    .balign 4096
table:                                      // 1 GB each: devices, then memory
    .quad 0x0000000000000401
    .quad 0x0000000040000705
    .fill 510, 8, 0
