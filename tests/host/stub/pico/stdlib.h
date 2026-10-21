// The PC stand-in of pico/stdlib.h for the host tests: a clock the test moves (fake_us).
#pragma once
#include <stdint.h>
typedef uint64_t absolute_time_t;
extern uint64_t fake_us;
static inline absolute_time_t get_absolute_time(void) { return fake_us; }
static inline uint32_t to_ms_since_boot(absolute_time_t t) { return (uint32_t)(t / 1000u); }
static inline uint32_t time_us_32(void) { return (uint32_t)fake_us; }
