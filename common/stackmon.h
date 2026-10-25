// The stacks of both cores and how deep they went (2026-10-17, 2026-10-25).
//
// The lwIP interrupt (Wi-Fi, web, mDNS) runs on the stack of core 0 on top of the main loop, and mDNS of lwIP has
// frames of up to 2 KB (mdns_handle_probe_tiebreaking 2104 B, the branch of mdns_recv 3.3 KB); the main loop goes
// to ~3.8 KB (the web, the shell, bench check with a frame of 1.6 KB). Measured under full load 5176 B, the worst
// case (gcc -fcallgraph-info=su) ~7.5 KB. Until 2026-10-25 core 0 had 6 KB in SCRATCH_Y and the top of SCRATCH_X,
// right above the stack of core 1: an overflow would have overwritten the top of the stack of core 1.
// Since then core 0 has the top 16 KB of the main RAM (firmware/ld/section_end.incl, HEAP_LIMIT in
// firmware/CMakeLists.txt; the upper half SRAM4-7 has few bank collisions, 'bus perf'), core 1 keeps the bottom
// 2 KB of SCRATCH_X (STACKMON_CORE1_BOTTOM, devio_start) and the rest of SCRATCH_X is its alone. MSPLIM guards the
// bottom of both stacks (PICO_USE_STACK_GUARDS): an overflow stops the core with a HardFault (no reboot, no record
// yet) instead of quietly overwriting the stack of the other core.
// stackmon_paint() at the very start of main fills the free parts with a pattern, the rest reads how much of it
// was overwritten since. 'dpi' in expert mode and 'mem' show it.

#pragma once

#include <stdint.h>

extern uint32_t __scratch_x_start__[];
extern uint32_t __StackTop[], __StackBottom[];  // core 0 (firmware/ld/section_end.incl)
#define STACKMON_CORE1_BOTTOM __scratch_x_start__
#define STACKMON_CORE1_SIZE 2048u
#define STACKMON_CORE0_SIZE ((unsigned)((uintptr_t)__StackTop - (uintptr_t)__StackBottom))   // 16 KB

void stackmon_paint(void);              // first thing in main, before core 1 starts
uint32_t stackmon_core0(void);          // bytes of stack core 0 used at most (of STACKMON_CORE0_SIZE)
uint32_t stackmon_core1(void);          // bytes of stack core 1 used at most (of STACKMON_CORE1_SIZE)
