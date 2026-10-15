// DPP-1, the parallel port card of SAPI-1 (2x 8255), emulated with a PMD32-SD on one channel (step 17).
// SAPIemu docs/desky/DPP-1.md: base 00h-38h by switch S1 (default 28h), channel 1 = base+0..3, channel 2 = base+4..7.
// ECMON (the DPP variant) and the CP/M BIOS of J. Biba use the PMD32-SD on channel 2 of 28h: 2Ch-2Fh, CW C4h.
// Configured in /DPI/DPI.INI:
//   [card.pmd]
//   type=DPP-1
//   base=28h
//   pmd_channel=2
//   pmd_card=/PMD32            ; the folder that plays the SD card of the PMD32-SD (images.cfg in it)
//   drive_a=1614.2MB           ; images of drives A-D (CP/M D: and E: are A and B), relative to pmd_card
//   wp_a=1                     ; write protected
// Without the section (or with enable=0) the card is off. The Z80 side runs on core 1 (devio), the PMD32-SD on core 0.

#pragma once

#include <stdbool.h>

bool dpp1_init(void);                   // after config_load and devio_init, before devio_start; false = off
void dpp1_poll(void);                   // main loop: the PMD32-SD
void dpp1_reset(void);                  // SAPI reset (/RES): both 8255 back to mode 0, inputs
void dpp1_print(void);                  // console
void dpp1_command(char *args);          // console: pmd [mount <A-D> <image> [wp] | eject <A-D> | list]
