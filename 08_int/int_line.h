// Interrupts to the Z80: pull /INT0, wait for /INTA, release /INT0 (JP1/JP2 on DPI-1L in INT)

#pragma once

#include <stdint.h>
#include <stdbool.h>

// Raise one interrupt. Returns NULL and the time /INT0 low -> /INTA low in *latency_ns,
// or an error text (no /INTA within 10 ms: interrupts disabled in the Z80, or jumpers not in INT).
const char *int_raise(uint32_t *latency_ns);
