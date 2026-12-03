// The cassette recorder of the DSM-1 (step 19b): a .DTP tape on the SD card ("bytes with gaps", tools/tape.py).
// The tape moves in tape time only while the computer runs the motor (relay bit 5 with KAZ); RD = 1 plays, RD = 0
// records from the current position on (the rest of the tape is overwritten, as on a real tape). Core 0 (FatFs).

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ff.h"

#define TAPE_BAUD 2400

bool tape_load(const char *path, bool wp);      // insert, rewound; path on the SD card ("/TAPE/X.DTP")
bool tape_new(const char *path);                // a new empty tape, inserted
void tape_eject(void);
void tape_rewind(void);
void tape_set_wp(bool wp);
bool tape_loaded(void);
bool tape_wp(void);

// the DSM-1, while the motor runs: tape time goes on by `us`
// playing: every byte whose character has ended by now goes to `deliver`
void tape_play(uint32_t us, void (*deliver)(uint8_t b));
// recording: a character starts on the line now (tape time), `frame_bits` long at 2400 Bd
void tape_record_advance(uint32_t us);
void tape_record_char(uint8_t b, uint8_t frame_bits);
void tape_stop(void);                           // the motor stopped or the mode changed: flush a recording

void tape_sd_leaving(void);                     // the SD card goes to the PC
void tape_sd_back(void);
void tape_print(void);
const char *tape_image(void);           // the open tape, NULL = none
FIL *tape_image_file(void);      // its file, NULL = none (sdguard.c, core 0)
