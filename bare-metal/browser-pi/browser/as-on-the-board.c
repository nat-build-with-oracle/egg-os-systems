// For ./try: the Cortex-A53 of a Raspberry Pi 3 has no cryptography instructions, that of QEMU has. This hides them from the program, as a real board would
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
unsigned long getauxval(unsigned long kind)
{
    unsigned long (*real)(unsigned long) = (unsigned long (*)(unsigned long))dlsym(RTLD_NEXT, "getauxval");
    const unsigned long all = real(kind), board = 0x887;       // fp asimd evtstrm crc32 cpuid, as /proc/cpuinfo of a 3 A+ says
    if (kind == 16 && getenv("SAY_HWCAP")) fprintf(stderr, "hwcap asked: %lx, told %lx\n", all, all & board);
    return kind == 16 ? all & board : kind == 26 ? 0 : all;
}
