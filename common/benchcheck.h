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
// The start gate (plan 9f, both boards since 2026-10-26; DPI-1: also the ECMON signature, not with mem1): the Z80 held in WAIT (SAPI switched on, a cold start); one bus
// master session from that WAIT checks the emulated cards against the rack and mutes, then the Z80 runs its first
// instruction with the right cards. NULL = done; else why not: WAIT released, the Z80 runs, the check comes later.
const char *bench_check_gate(void);
void bench_check_warm(void);            // before warm_restore: the mutes kept over a restart of the DPI
