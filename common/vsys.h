// VSYS, the supply of the Pico behind its input diode (2026-10-17). Without the USB cable the DPI runs only from
// the +5 V of the SAPI bus; a too low VSYS (when Wi-Fi joins, the CYW43 draws its peaks) is the first suspect
// for a DPI that starts again by itself ('start (brown-out ...)' in the log).
//
// On the Pico 2 W VSYS/3 is on GPIO29, which is also the clock of the CYW43 SPI: a measurement takes the CYW43
// lock (no SPI transfer meanwhile) and lasts some 30 us; the driver sets the pin back for its next transfer.
// Once a second, every 0.2 s in the first 20 s after the start. A 1 Hz sample does not see short dips (those end
// in a reset, which the log names), it shows how much margin there is.

#pragma once

#include <stdint.h>

void vsys_poll(void);                   // main loop
uint32_t vsys_mv(void);                 // the last value, 0 = none yet
uint32_t vsys_min_mv(void);             // the lowest since the start
uint32_t vsys_max_mv(void);
