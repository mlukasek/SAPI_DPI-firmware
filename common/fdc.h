// Floppy controllers with DMA (2026-10-19, DPI-1 only): FDC-1 (FDC-1A + FDC-1B) and MFC-1A, an 8272 (NEC 765) with
// an 8257 DMA controller (channel 2) on ports 04h-0Fh. Following SAPIemu (src/chips/i8272, i8257, src/cards/fdc1,
// mfc1a; docs/desky/FDC-1.md, MFC-1A.md), rewritten for the DPI.
//
// Ports (the PROMs D5B and DD9):
//   FDC-1   04h-0Bh 8257 (04h ch2 address, 05h ch2 count, 06h/07h ch3, 08h mode W / status R; 09h-0Bh mirrors),
//           0Ch 8272 MSR, 0Dh 8272 data, 0Eh W D1 D0 drive of SA2, D2 = 8272 reset, D3 INT enable; R: SA2 of that
//           drive (D1 = 8", D0 = DD), 0Fh W motors and head load
//   MFC-1A  04h, 05h, 08h 8257; 0Ch, 0Dh 8272; 0Fh W drive register: D1 D0 drive, D3 D2 motor, D4 INT enable,
//           D5 = 8272 reset, D6 = 1 drives on (the boards as made, EC1045 2026-10-07)
//
// Fast, not timed: core 1 answers every port at once (MSR, command and result bytes, SEEK and RECALIBRATE end at
// once, SENSE INTERRUPT STATUS reports them). READ, WRITE, READ ID, READ TRACK and FORMAT go to core 0: the sector
// from the image on the SD card, and the DMA as bus master in one go (128 B about 130 us, the Z80 stops meanwhile)
// with the address and count of 8257 channel 2; then the result phase. All the known BIOSes poll the MSR and let
// the TC of the 8257 end a sector; none needs the byte timing of the disk.
//
// Disks: plain images, the format by their size (as SAPIemu): 256256 8" SS SD 77x26x128 FM (.img, .8sd), 1474560
// 3.5" HD, 1228800 5.25" HD, 737280 / 368640 DD, 327680 / 163840 SAPI-1.5 (.sp2/.sp1, 16x256). C = track,
// H = head, R = 1..n. ImageDisk (.imd) not yet.
//   [card.fdc]                 ; or [card.mfc] with type=MFC-1A; one of them (the same ports)
//   type=FDC-1
//   folder=/FDC
//   drive_a=CPM22P_48AF_Perina.img
//   wp_a=1                     ; drive_b .. drive_d, wp_b .. wp_d
// The SA2 switches of the FDC-1B follow the image (8" for FM and HD, DD for MFM).

#pragma once

#include <stdbool.h>
#include "ff.h"

bool fdc1_init(void);                   // [card.fdc] type=FDC-1
bool mfc1a_init(void);                  // [card.mfc] type=MFC-1A
void fdc_poll(void);                    // main loop: the commands that need the disk and the DMA
void fdc_reset(void);                   // SAPI reset
void fdc_print(void);
void fdc_command(char *args);           // console 'disk mount|eject fdc <A-D> ...'
void fdc_sd_leaving(void);
void fdc_sd_back(void);
const char *fdc_image(int drive);       // the image in drive 0-3, NULL = none (the web marks it "in use")
FIL *fdc_image_file(int drive);  // its file, NULL = none (sdguard.c, core 0)
