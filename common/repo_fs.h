// Repository API: the part that needs the SD card (FatFs) runs on core 0 (docs/unicard.md 8a).
// repo.c (core 1 handlers) hands over one request at a time; core 0 runs it in repo_service() -> repo_fs_execute().
// While a request is pending the next Z80 access to the repository ports waits (RDY); writes are queued.

#pragma once

#include <stdint.h>
#include <stdbool.h>

#define REPO_REQ_DIRNEXT 0xF2           // internal: load the next directory record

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
    uint8_t data[256];
} repo_res_t;

// Core 0. The default (no SD support linked) answers NOT_IMPLEMENTED; common/repo_fs.c is the real one.
void repo_fs_execute(const repo_req_t *req, repo_res_t *res);

// Call from the core 0 main loop as often as possible: runs a pending request.
void repo_service(void);
