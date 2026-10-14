// One emulated input port: the PIO answers Z80 reads (IN) of a chosen port with bytes from the ARM

#pragma once

#include <stdint.h>
#include <stdbool.h>

// Claim a state machine and load the program. Call once after dpi_bus_init_passive().
void port_in_init(void);

// Start answering reads of 'port'. The TX FIFO is cleared; fill it with port_in_put() right away.
void port_in_enable(uint8_t port);

// Stop answering, D0-D7 released.
void port_in_disable(void);

bool port_in_enabled(void);

// Queue the byte for one future read of the port. Returns false if the FIFO (8 bytes) is full.
bool port_in_put(uint8_t value);
