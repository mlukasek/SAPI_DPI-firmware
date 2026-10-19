// The real ZRD-1V / ZRMD-1 RAM disk in the rack, read and written by the DPI as bus master (common/bm, zrd):
// backup to a file on the SD card and back, as a raw image (.bin, any other name) or as Intel HEX (.hex: 32-byte
// data records, an extended linear address record (04) at every 64 KB, as the 4 MB images of the author), a compare,
// and the line protocol of tools/zrd.py for the PC (hex lines over the console). JP1/JP2 in BM.
// The jobs run piece by piece from the main loop (4 KB in one bus master session of about 5 ms, then the Z80 runs
// for a while), so the emulated cards and the console go on meanwhile. The SD card can then go to the PC as a USB
// disk ('sd pc') for the fastest transfer of the files.
//   [bus]
//   zrd_port=60h       ; the first port of the real card (ZRD-1V: jumpers, multiple of 4)
// Console (firmware/commands.c; zrdhw_command keeps the old names below):
//   ramdisk [stop]                        state, the job running; stop it                    (zrdhw)
//   ramdisk save [file] [addr len]        RAM disk -> SD (no file: /ZRMD/ZRDnnn.BIN, the first free number) (zrdsave)
//   ramdisk load <file> [addr]            SD -> RAM disk, every 4 KB read back and compared  (zrdload)
//   ramdisk verify <file> [addr]          compare only                                       (zrdverify)
//   zrddump <addr> <len>, zrdput <addr> <hex> <sum>    tools/zrd.py (hex numbers)
//   bus in <port>, bus out <port> <value> one bus master cycle (hex)                         (bmin, bmout)

#pragma once

#include <stdbool.h>

void zrdhw_init(void);                  // after config_load: the port
void zrdhw_poll(void);                  // main loop: the next piece of a job
bool zrdhw_command(const char *cmd, char *a1, char *a2, char *a3);   // console; false = not one of ours
void zrdhw_print(void);                 // the real card: the job, the last job (details: registers, bus)
bool zrdhw_busy(void);                  // a job runs or has a result to show
bool zrdhw_running(void);               // a job runs (firmware/benchtest.c waits for its backup)
const char *zrdhw_last(bool *bad);      // the result of the last job, "" = none; *bad: it stopped or differed
void zrdhw_sd_leaving(void);            // the SD card goes to the PC: a job with a file stops
