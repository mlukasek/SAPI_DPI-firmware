// RPD-1 floppy disk controller of the SAPI-1 (boards RPD-1A + RPD-1B), from SAPIemu src/cards/rpd1.cpp and
// docs/desky/RPD-1.md. No FDC chip and no DMA: the software (BIOS ECBIR8 of ECMON choice 1, EBIOS of MIKOS/D)
// sees the FM byte stream of the disk through a data register and finds marks, sectors and CRCs itself.
//   RPD-1A 20h-23h  8253 (data lines reversed): counter 0 time-out (byte clock), counter 1 write gate / data mark
//                   window (0.5 us clock, started by an ID mark), counter 2 counts the CPU transfers (OVFL)
//          24h      data register: a byte from the disk / to the disk
//          25h      read: D7-D5 control D7-D5, D4 OVFL, D3 TOUT, D2 /DR (0 = byte ready or wanted)
//                   write: D7-D5 jump table, D3 RAM (find an ID mark), D2 RDM (find a data mark), D1 WE, D0 RE
//   RPD-1B 3Ch      write: D5 INTE, D3 T43, D2 DIR (1 = inwards), D1 FR, D0 SEL; read: D7 HLR, D6 STR, D5 T00,
//                   D4 INDX, D3 WP, D2 RDY, D1 WF, D0 INR
//          3Dh      head load (unloads after 8 revolutions), 3Eh one step, 3Fh test interrupt
// Disks: 8" IBM 3740, 77 tracks x 26 sectors x 128 B, FM, a byte every 32 us, 166.7 ms a revolution. Images of
// 256256 bytes, sectors in the order of their IDs (as the .8SD images of the PMD32-SD). The disk turns with the
// time of the Pico; the track (gaps, marks, CRCs) is computed from the image, the head reads what passes under it.
//   [card.rpd]
//   type=RPD-1
//   folder=/PMD32              ; where the images are (a drive with a path from / takes it as it is)
//   drive_a=1618_2.8SD         ; drive 0 (B: in CP/M of ECMON choice 1), wp_a=1 write protected
//   drive_b=                   ; drive 1 (C:)
//   step_ms=8                  ; step time of the drive (Consul 7213: 8 ms, 7212: 12 ms)
//   settle_ms=35               ; head load time

#pragma once

#include <stdbool.h>
#include "ff.h"

bool rpd1_init(void);
void rpd1_poll(void);                   // core 0: tracks from the SD card, changed tracks back
void rpd1_reset(void);                  // SAPI reset
void rpd1_print(void);
void rpd1_command(char *args);          // console: rpd [mount <A|B> <image> [wp] | eject <A|B> | flush]
void rpd1_sd_leaving(void);
void rpd1_sd_back(void);
const char *rpd1_image(int drive);      // the open image of drive 0/1, NULL = none
FIL *rpd1_image_file(int drive); // its file, NULL = none (sdguard.c, core 0)
void rpd1_flush(void);                  // the changed tracks to the SD card now ('disk flush')
