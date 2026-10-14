// One emulated input port with WAIT: the PIO holds the Z80 with RDY until the ARM supplies the byte

#pragma once

#include <stdint.h>
#include <stdbool.h>

// Claim a state machine, load the program, install the PIO interrupt. Call once after dpi_bus_init_passive().
void port_wait_init(void);

// Start answering reads of 'port'. Every read is answered with 'value'; with 'counting' the value
// goes up by one after every read (00, 01, 02, ...). 'delay_us' = how long the ARM keeps the Z80 waiting
// before it answers (0 = as fast as possible), max 10000 us.
void port_wait_enable(uint8_t port, uint8_t value, bool counting, uint32_t delay_us);

// Stop answering, RDY and D0-D7 released.
void port_wait_disable(void);

// Number of reads answered since port_wait_enable().
uint32_t port_wait_answered(void);
