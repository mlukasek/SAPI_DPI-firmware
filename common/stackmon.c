// The stacks of both cores and how deep they went, see stackmon.h.

#include "stackmon.h"

extern uint32_t __StackTop[];

#define PATTERN 0x5354434bu             // "STCK"

static uint32_t *const core1_bottom = STACKMON_CORE1_BOTTOM;
#define CORE1_TOP (core1_bottom + STACKMON_CORE1_SIZE / 4)

static uint32_t sp_now(void) {
    uint32_t sp;
    __asm volatile("mov %0, sp" : "=r"(sp));
    return sp;
}

void stackmon_paint(void) {
    // core 0: from the top of the stack of core 1 up to a little below where main is now
    for (uint32_t *p = CORE1_TOP; (uint32_t)p < sp_now() - 128; p++) *p = PATTERN;
    // core 1 is not running yet: all of its stack
    for (uint32_t *p = core1_bottom; p < CORE1_TOP; p++) *p = PATTERN;
}

// the lowest word of [from, to) that is not the pattern any more
static uint32_t *deepest(uint32_t *from, uint32_t *to) {
    uint32_t *p = from;
    while (p < to && *p == PATTERN) p++;
    return p;
}

uint32_t stackmon_core0(void) {
    return (uint32_t)((uint8_t *)__StackTop - (uint8_t *)deepest(CORE1_TOP, __StackTop));
}

uint32_t stackmon_core1(void) {
    return (uint32_t)((uint8_t *)CORE1_TOP - (uint8_t *)deepest(core1_bottom, CORE1_TOP));
}
