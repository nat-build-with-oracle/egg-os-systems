#include "coremark.h"
volatile ee_s32 seed1_volatile = 0, seed2_volatile = 0, seed3_volatile = 0x66, seed4_volatile = ITERATIONS, seed5_volatile = 0;
ee_u32 default_num_contexts = 1;
void start_time(void) { }
void stop_time(void) { }
CORE_TICKS get_time(void) { return 20; }                       // always the same words at the end
secs_ret time_in_secs(CORE_TICKS ticks) { return (secs_ret)ticks; }
void portable_init(core_portable *p, int *argc, char *argv[]) { (void)argc, (void)argv; p->portable_id = 1; }
void portable_fini(core_portable *p) { p->portable_id = 0; }
