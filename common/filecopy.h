// Copying a file or a folder on the SD card in the background (2026-11-18, the web page Files: Copy to).
//
// One copy at a time, 2 KB per pass of the main loop (as an upload, web.c), so the emulated cards and the web go
// on meanwhile. Each file goes into ~DPICPY.TMP in its new folder first, then it is read back and its CRC32
// compared with the original, and only then renamed to its name: a copy cut off (SD card to the PC, Stop, a
// full card) never leaves half a file under the right name. A folder is copied with everything in it (folders in
// folders down to 8 levels); hidden and system entries and SECRET.INI are left out. The buffer and both files
// live in a page lent from the pool (pool_lend) for as long as the copy runs.

#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { FILECOPY_IDLE = 0, FILECOPY_SCAN, FILECOPY_COPY, FILECOPY_VERIFY, FILECOPY_DONE, FILECOPY_ERROR };

typedef struct {
    uint8_t state;
    const char *error;                  // FILECOPY_ERROR: why
    const char *from, *to;              // as asked ("/A/B")
    const char *now;                    // the file being copied
    uint32_t files, bytes;              // copied so far (all files)
    uint32_t file_bytes, file_size;     // the file being copied
    uint32_t ms;                        // since the start (or how long it took)
} filecopy_info_t;

// from, to: FatFs paths "0:/A/B", checked by the caller (web_api.c: sdguard); 0 = started, else an HTTP status
// and *msg why. A file may replace one that is there (overwrite); a folder only goes where nothing is.
int filecopy_start(const char *from, const char *to, bool overwrite, const char **msg);
bool filecopy_busy(void);
void filecopy_poll(void);               // main loop: one step
void filecopy_stop(void);               // what is copied stays, the file being copied goes
void filecopy_sd_leaving(void);         // the card goes to the PC: stop, files closed first
void filecopy_info(filecopy_info_t *i);
