// The button SW2 of the DPI-1 (2026-10-21): read from the status register U6 as the bus monitor left it (no read of
// its own, the Z80 never waits for it; only while SAPI has power). A short press shows the IP address of the DPI,
// a long one (2 s) lends the SD card to the PC as a USB disk, or takes it back (notice.h). Core 0, main loop.

#pragma once

#include <stdbool.h>

void button_poll(void);                 // main loop, every 20 ms
void button_press(bool long_press);     // what a press does (also 'bus btn short|long' in the console)
