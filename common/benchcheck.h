// Are the physical cards of DPI.INI [bench] in the rack? Bus master reads of registers without side effects, each
// with D0-D7 charged to 00h and to FFh first (bm_in_charged): an empty bus reads the charge back, a card its own
// value. Signatures from SAPIemu docs/desky (2026-10-18). Memory cards (RAM-1V, AND-1V, CGA-1V) only on the DPI-1.
#pragma once

#include <stdbool.h>

void bench_check_request(void);         // check again soon (start, SAPI on again, [bench] changed)
void bench_check_poll(void);            // main loop: runs a requested check once SAPI has run for 2 s
void bench_check_run(void);             // now (console 'bench check')
void bench_check_print(void);           // the block "bench check": one line per card, the last results
const char *bench_check_emulated(void); // the emulated cards against the rack, the last check ("" = not checked)
