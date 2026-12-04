// Repository API: the part that needs the SD card (FatFs) runs on core 0 (docs/unicard.md 8a).
// repo.c (core 1 handlers) hands over one request at a time; core 0 runs it in repo_service() -> repo_fs_execute().
// While a request is pending the next Z80 access to the repository ports waits (RDY); writes are queued.

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define REPO_REQ_DIRNEXT 0xF2           // internal: load the next directory record
#define REPO_REQ_PAGE    0xF3           // internal: write back the page if dirty, load the page with 'pos'

// The open file, shared by both cores. Core 1 reads and writes bytes in 'page' without waiting; when 'pos' leaves
// the page it asks core 0 (REPO_REQ_PAGE). Core 0 changes this only while a request is pending (core 1 waits).
#define REPO_PAGE 4096u
typedef struct {
    volatile bool open;
    uint8_t mode;                       // FA_READ 01h, FA_WRITE 02h, ... as the Z80 gave it (20h ignored)
    uint32_t pos;                       // logical position
    uint32_t size;                      // logical size, including bytes not written back yet
    bool valid;                         // page holds the file from page_pos on
    bool dirty;                         // page has bytes not written to the card yet
    uint32_t page_pos;                  // file offset of page[0], a multiple of REPO_PAGE
    uint32_t page_len;                  // bytes of the page that belong to the file
    uint8_t page[REPO_PAGE];
} repo_file_t;

extern repo_file_t repo_file;

typedef struct {
    uint8_t cmd;                        // command, or REPO_REQ_DIRNEXT
    uint8_t dir_cmd;                    // READDIR (41h) or FILELIST (42h) of the open directory
    uint16_t len;                       // parameter bytes
    uint8_t param[256];
} repo_req_t;

typedef struct {
    uint8_t err_code;                   // 0 = OK, else REPO_ERR_*
    uint8_t ff_res;                     // FatFs result for status byte 3
    uint8_t flags;                      // REPO_ST_DIR, REPO_ST_FILE_READ, ... as they are now
    uint16_t out_len;                   // command output on the data port (phase DOUTRQ), 0 = none
    uint16_t rec_len;                   // directory record streamed on the data port, 0 = none
    bool pending;                       // the command goes on in the background (NET CREATE/JOIN): status bit 6
                                        // IN_PROGRESS until core 0 calls repo_complete()
    uint8_t data[256];
} repo_res_t;

// Core 0. The default (no SD support linked) answers NOT_IMPLEMENTED; common/repo_fs.c is the real one.
void repo_fs_execute(const repo_req_t *req, repo_res_t *res);

// Call from the core 0 main loop as often as possible: runs a pending request.
void repo_service(void);

// Core 0: TCP and DNS commands 80h-89h (common/net.c); the default in repo_fs.c answers NOT_IMPLEMENTED.
void repo_net_execute(const repo_req_t *req, repo_res_t *res);

// Core 0: NET commands A0h-A9h (common/netgame.c); the default answers NOT_IMPLEMENTED.
void repo_netgame_execute(const repo_req_t *req, repo_res_t *res);
void repo_netgame_reset(void);          // RESET 00h: leave the room (core 0)
void repo_net_reset(void);              // RESET 00h: close the TCP connection, forget the DNS answer (core 0)

// Core 0: GETCONFIG 92h / SETCONFIG 99h on /DPI/DPI.INI (common/config.c, step 15); the defaults answer
// "no section" / NOT_IMPLEMENTED. repo_config_set returns a FatFs result (FRESULT).
bool repo_config_record(const char *section, unsigned n, uint8_t rec[80]);
int repo_config_set(const char *section, const char *key, const char *value);
// the same for a setting that applies at once (lines set, 2026-10-28): only the line in LOG.TXT differs
int config_set_now(const char *section, const char *key, const char *value);
// a key of DPI.INI for the next start, the log says who (MCP ini_set, 2026-12-03); FRESULT as repo_config_set
int config_set_later(const char *section, const char *key, const char *value, const char *who);

// Core 0: SDCARD B0h (DPI extension), the SD card as a USB disk on the PC (common/usb.c, step 16). Called after the
// repository's file and directory are closed. The default answers NOT_IMPLEMENTED.
void repo_sdcard_execute(const repo_req_t *req, repo_res_t *res);

// Core 0: WIFIINFO B1h (DPI extension, 2026-12-04; DPI INFO of DPI.COM), common/wifi.c. 32 bytes: the state as
// WIFISTATUS 93h (3 = connected), the IP address (4 bytes, 0 when not connected), the signal in dBm (signed byte,
// 0 = not connected), the name in the network without .local (bytes 6-31, NUL-padded).
void repo_wifi_info(repo_res_t *res);
bool repo_sdcard_lent(void);             // the PC has the card: file commands answer error 6, FatFs 12 (NOT_ENABLED)

// Core 0, main loop only (never from an lwIP callback): the end of a pending command. err = 0: 'len' bytes of
// output, else an error code for status byte 2. Ignored if the Z80 has started another command meanwhile.
void repo_complete(uint8_t err, const uint8_t *data, uint16_t len);

// Core 0: true once after the Z80 started a new command while one was pending (the pending one is dropped).
bool repo_take_cancel(void);
