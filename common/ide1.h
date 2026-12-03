// IDE-1: an IDE disk on one 8255 and a PMD32-SD connection on another (step 18). SAPIemu docs/desky/IDE-1.md:
// the software of SAPI (BIOS ECBIHD, IDE.MAC) uses the IDE 8255 on 58h-5Bh and the PMD32-SD 8255 on 5Ch-5Fh.
//   [card.ide]
//   type=IDE-1
//   ide_base=58h
//   pmd_base=5Ch
//   image=/IDE/SAPI_HDD.IMG    ; raw image, 16 slots of 8 MB (B: slot 0, C: slot 1 by default)
//   create_mb=128              ; create it if missing (0 = no)
//   readonly=0
//   pmd=0                      ; 1 = the PMD32-SD ([pmd32]) is on 5Ch (ECMON IDE-1 variant); DPP-1 or IDE-1, not both
// Both 8255 answer always, with or without a disk or a PMD32-SD, as on the real card.

#pragma once

#include <stdbool.h>
#include "ff.h"

bool ide1_init(const char *section, int n);     // piece n of CARD_MAX ([card.ide], [card.ide.2], 2026-10-19)
void ide1_reset(void);
void ide1_print(void);
void ide1_poll(void);                   // main loop: the sectors of the disks
void ide1_sd_leaving(void);
void ide1_sd_back(void);
const char *ide1_image(int n);          // the image open in piece n, NULL = none
FIL *ide1_image_file(int n);     // its file, NULL = none (sdguard.c, core 0)
