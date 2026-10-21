// Short messages of the DPI for the one at SAPI (2026-10-21, the button SW2): on the screen of SAPI when a display
// card the DPI can write is in the rack ([bench]), always on the console and in /DPI/LOG.TXT. Core 0, main loop.

#pragma once

#include <stdint.h>

// The message (UTF-8) for ms milliseconds; the card it went to ("AND-1V"), or NULL: console and log only (no
// display card the DPI can write, SAPI off, or the bus master could not).
const char *notice_show(const char *text, uint32_t ms);
void notice_poll(void);                 // main loop: the screen line back after its time
