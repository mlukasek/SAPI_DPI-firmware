// The content of the emulated RAM disk as Intel HEX or raw (2026-10-17): download and upload on the web
// (firmware/web_api.c, /api/v1/ramdisk), save, load and compare with files on the SD card from the console
// ('ramdisk save|load|verify' when the emulation sits on the port of the real card; firmware/commands.c).
// The format is that of the real card's backups (common/zrdhw.c) and of the author's 4 MB images: 32-byte data
// records, an extended linear address record (04) at the start of every 64 KB, CR LF, the end record 01. Loading
// also takes 02 (extended segment) and records of any length, and puts only the bytes the file has.
// The bytes come from and go to the RAM disk as the Z80 sees it (ramdisk_read/write: the cache included), so
// nothing has to be flushed first. One transfer at a time; the console jobs run piece by piece in the main loop.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "web.h"

void rdhex_poll(void);                          // main loop: the next piece of a console job
bool rdhex_busy(void);                          // a transfer runs (web or console)
void rdhex_print(void);                         // console 'ramdisk': the job, the last result
void rdhex_stop(void);                          // console: stop the job
void rdhex_sd_leaving(void);                    // the SD card goes to the PC: a console job stops

// console jobs (file on the SD card: .hex = Intel HEX, else raw); NULL = started, else why not
const char *rdhex_save(const char *file);       // NULL file: /ZRMD/RDnnn.HEX, the first free number
const char *rdhex_load(const char *file);
const char *rdhex_verify(const char *file);

// web: 0 = set up in r, else the HTTP status (msg: why)
int rdhex_web_get(bool hex, web_resp_t *r, const char **msg);
int rdhex_web_put(const web_req_t *q, bool hex, web_resp_t *r, const char **msg);
