// DPP-1, the parallel port card of SAPI-1 (2x 8255), steps 17 and 18. SAPIemu docs/desky/DPP-1.md: base 00h-38h
// by switch S1 (default 28h), channel 1 = base+0..3, channel 2 = base+4..7. ECMON (the DPP variant) and the CP/M
// BIOS of J. Biba use a PMD32-SD on channel 2 of 28h: 2Ch-2Fh, CW C4h.
//   [card.dpp]
//   type=DPP-1
//   base=28h
//   pmd_channel=2              ; the PMD32-SD ([pmd32]) on channel 1 or 2, 0 = not connected
// A second piece (2026-10-19): [card.dpp.2], another base (e.g. 30h), pmd_channel=0 by default.
// The Z80 side runs on core 1 (devio). See common/cards.h.

#pragma once

#include <stdbool.h>

bool dpp1_init(const char *section, int n);     // piece n of CARD_MAX ([card.dpp], [card.dpp.2]); false = off
void dpp1_reset(void);                  // SAPI reset (/RES): both 8255 back to mode 0, inputs
void dpp1_print(void);
