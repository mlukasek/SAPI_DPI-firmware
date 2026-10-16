// The stacks of both cores and how deep they went (2026-10-17).
//
// Scratch X (4 KB) and scratch Y (4 KB) lie one after the other. Core 0 starts at the top of Y and grows down;
// the SDK gives it 2 KB there and core 1 the top 2 KB of X, so core 0 had 4 KB before it ran into core 1. The
// lwIP interrupt (Wi-Fi, web, mDNS) runs on the stack of core 0 on top of the main loop, and mDNS of lwIP has
// frames of up to 2 KB: with it core 0 went down to 3840 B. So core 1 gets the bottom 2 KB of X instead
// (STACKMON_CORE1_BOTTOM, devio_start), the same fast memory, and core 0 has 6 KB.
// stackmon_paint() at the very start of main fills the free parts with a pattern, the rest reads how much of it
// was overwritten since. 'dpi' in expert mode shows it.

#pragma once

#include <stdint.h>

extern uint32_t __scratch_x_start__[];
#define STACKMON_CORE1_BOTTOM __scratch_x_start__
#define STACKMON_CORE1_SIZE 2048u
#define STACKMON_CORE0_SIZE 6144u       // from the top of scratch Y down to the top of the stack of core 1

void stackmon_paint(void);              // first thing in main, before core 1 starts
uint32_t stackmon_core0(void);          // bytes of stack core 0 used at most (of STACKMON_CORE0_SIZE)
uint32_t stackmon_core1(void);          // bytes of stack core 1 used at most (of STACKMON_CORE1_SIZE)
