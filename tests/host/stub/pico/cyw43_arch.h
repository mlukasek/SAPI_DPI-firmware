// The PC stand-in of pico/cyw43_arch.h for the host tests: the lwIP lock does nothing, the clock is fake_us.
#pragma once
#include "pico/stdlib.h"
static inline void cyw43_arch_lwip_begin(void) {}
static inline void cyw43_arch_lwip_end(void) {}
