// Which paths of the SD card the network may touch (2026-11-18, moved from firmware/web_api.c): the web, the MCP
// server, the copy (filecopy.c) and later FTP use the same rules.
//
// SECRET.INI (the passwords) and the old /DPI.INI (could have them) are never listed nor read nor changed. Paths
// from the network are cleaned first: FatFs would also open "/DPI/./SECRET.INI", "//DPI/SECRET.INI" or
// "/DPI/SECRET.INI." (found 2026-10-17), so an opened file is compared with them as a directory entry too.

#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "ff.h"

#define SDG_PATH_MAX 90                 // the longest path from the network

#define SDG_UPLOAD_TMP "~DPIUPL.TMP"    // an upload until it has all come (web_api.c)
#define SDG_COPY_TMP   "~DPICPY.TMP"    // a copy until it reads back right (filecopy.c)
#define SDG_FTP_TMP    "~DPIFTP"        // ~DPIFTP0.TMP, ~DPIFTP1.TMP: STOR of an FTP session (ftpd.c)

// "/A/B" from the network into out: no empty parts, no "." or "..", no name ending in a dot or a space, none of
// the characters FatFs does not take; false = refuse
bool sdg_clean_path(const char *in, char *out, size_t size);

// never listed nor touched: SECRET.INI in /DPI, DPI.INI in the root (dir "/A/B" or "/", name without the folder)
bool sdg_hidden(const char *dir, const char *name);

// the temporary file of an upload or a copy
bool sdg_temp_name(const char *name);

// the same directory entry as SECRET.INI or the old /DPI.INI (an open file f)
bool sdg_secret_file(FIL *f);

// the file names (without the folder) of the images the emulated cards have open; how many
int sdg_open_images(const char **names, int max);

// Open fpath ("0:/A/B") to read. An image an emulated card has open (a mounted diskette, disk, RAM disk, tape)
// FatFs (FF_FS_LOCK) refuses to open again, even to read (FR_LOCKED): then the card writes out what it holds (the
// cache of the RAM disk, the tracks of RPD-1, the buffer of its file: f_sync) and f becomes a copy of the card's
// own FIL from the start of the file, borrowed = true (2026-12-03, Martin: download an image in use, as Unicard).
// The copy reads the file as it is on the SD card; what the card writes meanwhile may come in or not. Close it
// only with sdg_close_read (f_close would take the lock away from the card), and before each read ask
// sdg_still_open: an image ejected meanwhile is not read any more. Core 0, the main loop (the cards use their files
// there too).
FRESULT sdg_open_read(FIL *f, const char *fpath, bool *borrowed);
bool sdg_still_open(const char *fpath);
void sdg_close_read(FIL *f, bool borrowed);

// an image an emulated card has open lies somewhere in the folder dir ("/A/B" or "0:/A/B"): moving or renaming
// the folder would leave the card with a path that is gone (FatFs locks only the file itself)
bool sdg_image_under(const char *dir);
