// Repository API core, see repo.h, repo_fs.h and docs/unicard.md
//
// The protocol is a small state machine:
//   OUT command   -> the command either finishes at once, or wants parameters (phase PARAMRQ), or has output
//                    ready (phase DOUTRQ), or goes to core 0 (SD card) as a request
//   OUT data      -> one parameter byte (B = byte, S = string ended by any byte < 20h); the last one runs it
//   IN data       -> next output byte, or the next byte of a directory record
//   IN status     -> 4 status bytes (master, command, count or error code, FatFs result), then 00
// Every command write and every data access rewinds the status pointer.
//
// Requests to core 0 (step 13d): while one is pending ('busy'), the next Z80 access to our ports waits in the handler
// (reads and writes both hold the Z80 with RDY, DEVIO_WRITE_WAIT). Core 1 never touches FatFs.

#include <string.h>
#include <time.h>

#include "pico/stdlib.h"
#include "pico/aon_timer.h"
#include "pico/platform.h"
#include "hardware/sync.h"
#include "dpi_lock.h"
#include "devio.h"
#include "repo.h"
#include "repo_fs.h"

enum { PH_DONE, PH_PARAMRQ, PH_DOUTRQ, PH_PROGRESS };   // PROGRESS: NET CREATE/JOIN, status bit 6

#define CMD_RESET     0x00
#define CMD_ASCII     0x01
#define CMD_SHASCII   0x02
#define CMD_STSR      0x03
#define CMD_STORNO    0x04
#define CMD_REV       0x05
#define CMD_REVD      0x06
#define CMD_BOOT      0x07
#define CMD_INTCALLER 0x11
#define CMD_READDIR   0x41
#define CMD_FILELIST  0x42
#define CMD_NEXT      0x43
#define CMD_RTCSETD   0x60
#define CMD_RTCSETT   0x61
#define CMD_RTCGETD   0x62
#define CMD_RTCGETT   0x63
#define CMD_WIFISTATUS 0x93
#define CMD_GETCONFIG 0x92
#define CMD_INFO      0x95

// commands that core 0 runs (SD card), with their parameter formats
static const struct { uint8_t cmd; const char *fmt; } fs_cmds[] = {
    {0x00, ""},         // RESET: close everything, CWD = /
    {0x20, ""},         // GETFREE
    {0x21, "S"},        // CHDIR
    {0x22, ""},         // GETCWD
    {0x30, "S"},        // STAT
    {0x31, "S"},        // UNLINK
    {0x32, "BBS"},      // CHMOD
    {0x33, "BBBBBBS"},  // UTIME (6 bytes ignored, date and time in the string, as the Unicard)
    {0x34, "SS"},       // RENAME
    {0x40, "S"},        // MKDIR
    {0x41, "S"},        // READDIR
    {0x42, "S"},        // FILELIST
    {0x43, ""},         // NEXT
    {0x50, "BS"},       // OPEN: mode, path
    {0x52, ""},         // TRUNC
    {0x53, ""},         // SYNC
    {0x54, ""},         // CLOSE
    {0x80, ""},         // TCPSTATUS     (network commands: common/net.c, step 14b)
    {0x81, "BBBB"},     // TCPIP
    {0x82, "BB"},       // TCPPORT
    {0x83, ""},         // TCPOPEN
    {0x84, ""},         // TCPCLOSE
    {0x85, "X"},        // TCPSEND: WORD length (bit 15 = push), then the data
    {0x86, "BB"},       // TCPRECV: WORD max
    {0x88, "S"},        // DNSREQ
    {0x89, ""},         // DNSRES
    {0x92, "S"},        // GETCONFIG: section (records of 80 B, common/config.c, step 15)
    {0x99, "SSS"},      // SETCONFIG: section, key, value
    {0xB0, "B"},        // SDCARD (DPI extension): 1 = SD card to the PC as a USB disk, 0 = back, FFh = state
    {0xB1, ""},         // WIFIINFO (DPI extension): state, IP address, signal, name (common/wifi.c)
    {0xA0, ""},         // NET STATUS    (game relay: common/netgame.c, step 14c, docs/net.md)
    {0xA1, "BBBBBBBBBBBBBBBBBBBBBBB"},  // CREATE: game W, build W, slots, bytes, settings length, 16 settings
    {0xA2, "BBBBS"},    // JOIN: game W, build W, code
    {0xA3, ""},         // LEAVE
    {0xA4, "B"},        // READY
    {0xA5, "BBBBBB"},   // SEND: frame W, 4 input bytes
    {0xA6, "BB"},       // POLL: frame W
    {0xA7, "BBBB"},     // HASH: frame W, hash W
    {0xA8, "BBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBBB"},  // MSG: to, length, 32 bytes
    {0xA9, ""},         // RECV
};

#define CMD_OPEN  0x50
#define CMD_SEEK  0x51
#define CMD_TRUNC 0x52
#define CMD_SYNC  0x53
#define CMD_CLOSE 0x54
#define CMD_TELL  0x55
#define CMD_SIZE  0x56

repo_file_t repo_file;          // the open file and its page (repo_fs.h)

static struct {
    uint8_t phase;
    uint8_t cmd;
    bool err;
    uint8_t err_code;
    uint8_t ff_res;             // last FatFs result
    uint8_t flags;              // REPO_ST_DIR, REPO_ST_FILE_* from core 0
    uint8_t sts_pos;            // next status byte 0..3, 4 = past the end
    const char *fmt;            // parameter format of the running command
    uint8_t fmt_pos;
    uint8_t buf[256];           // parameters, then the output
    uint16_t len;               // parameter bytes stored
    uint8_t count;              // PARAMRQ: free space left; DOUTRQ: output bytes left
    uint8_t out_pos;
    uint8_t rec[256];           // directory record being streamed
    uint16_t rec_len, rec_pos;
    uint8_t dir_cmd;            // READDIR or FILELIST of the open directory
} st;

static volatile bool busy;      // a request is waiting for core 0
static volatile bool cancel;    // a pending NET command was replaced by a new command (repo_take_cancel)
static repo_req_t req;

static uint8_t base;
static dpi_lock_t lock;        // core 1 handlers against the console and repo_service on core 0
static volatile bool boot_request;

// ---- helpers ----

static void __not_in_flash_func(fail)(uint8_t code) {
    st.err = true;
    st.err_code = code;
    st.phase = PH_DONE;
}

static void output(uint16_t n) {
    st.phase = PH_DOUTRQ;
    st.out_pos = 0;
    st.count = (uint8_t)n;
    st.err = false;
}

static void want_params(const char *fmt) {
    st.phase = PH_PARAMRQ;
    st.fmt = fmt;
    st.fmt_pos = 0;
    st.len = 0;
    uint8_t strings = 0;
    for (const char *f = fmt; *f; f++) {
        strings += (*f == 'S');
    }
    st.count = (uint8_t)(255 - strings);    // as the Unicard: 255 minus one byte per string terminator
}

static const char *fs_format(uint8_t cmd) {
    for (size_t i = 0; i < sizeof(fs_cmds) / sizeof(fs_cmds[0]); i++) {
        if (fs_cmds[i].cmd == cmd) return fs_cmds[i].fmt;
    }
    return NULL;
}

// hand the command over to core 0
static void __not_in_flash_func(post)(uint8_t cmd) {
    req.cmd = cmd;
    req.dir_cmd = st.dir_cmd;
    req.len = st.len;
    memcpy(req.param, st.buf, st.len);
    busy = true;
}

// Wi-Fi state for WIFISTATUS and INFO (MZPico numbering, common/wifi.h). Without the Wi-Fi module: 6 = not supported.
uint8_t __attribute__((weak)) repo_wifi_state(void) {
    return 6;
}

// INFO byte 3 features of the network modules: 08h NET (common/netgame.c). Without it: none.
uint8_t __attribute__((weak)) repo_net_features(void) {
    return 0;
}

// ---- RTC (AON timer of the RP2350) ----

static bool rtc_get(struct tm *t) {
    return aon_timer_get_time_calendar(t);
}

static bool rtc_set(const struct tm *t) {
    struct tm copy = *t;
    return aon_timer_set_time_calendar(&copy);
}

static bool valid_date(int d, int m, int y) {
    static const uint8_t days[12] = {31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12 || d < 1 || d > days[m - 1]) {
        return false;
    }
    bool leap = (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
    return !(m == 2 && d == 29 && !leap);
}

// ---- commands ----

static void run_params(void) {
    if (fs_format(st.cmd)) {            // a file system command: core 0
        post(st.cmd);
        return;
    }
    struct tm t;
    switch (st.cmd) {
    case CMD_SEEK: {                    // mode (0 from the start, 1 from the end, 2 forward, 3 back), DWORD
        if (!repo_file.open) { fail(REPO_ERR_NO_FILE); return; }
        uint32_t n = st.buf[1] | st.buf[2] << 8 | st.buf[3] << 16 | (uint32_t)st.buf[4] << 24;
        uint64_t from = st.buf[0] == 1 ? repo_file.size : st.buf[0] >= 2 ? repo_file.pos : 0;
        if (st.buf[0] > 3) { fail(REPO_ERR_BAD_PARAM); return; }
        if (st.buf[0] == 1 || st.buf[0] == 3) {
            repo_file.pos = n > from ? 0 : (uint32_t)(from - n);       // before the start: 0 (as MZPico)
        } else {
            repo_file.pos = (uint32_t)(from + n);
        }
        break;
    }
    case CMD_RTCSETD:                   // D, M, Y-1980
        if (!valid_date(st.buf[0], st.buf[1], 1980 + st.buf[2]) || !rtc_get(&t)) {
            fail(REPO_ERR_BAD_PARAM);
            return;
        }
        t.tm_mday = st.buf[0];
        t.tm_mon = st.buf[1] - 1;
        t.tm_year = 80 + st.buf[2];     // struct tm counts years from 1900
        if (!rtc_set(&t)) fail(REPO_ERR_BAD_PARAM);
        break;
    case CMD_RTCSETT:                   // H, M, S
        if (st.buf[0] > 23 || st.buf[1] > 59 || st.buf[2] > 59 || !rtc_get(&t)) {
            fail(REPO_ERR_BAD_PARAM);
            return;
        }
        t.tm_hour = st.buf[0];
        t.tm_min = st.buf[1];
        t.tm_sec = st.buf[2];
        if (!rtc_set(&t)) fail(REPO_ERR_BAD_PARAM);
        break;
    default:
        fail(REPO_ERR_NOT_IMPLEMENTED);
    }
}

static void command(uint8_t c) {
    st.sts_pos = 0;
    if (c == CMD_STSR) {                // only rewinds the status pointer
        return;
    }
    if (st.phase == PH_PROGRESS) {
        cancel = true;                  // a new command drops the pending CREATE/JOIN (as the Unicard)
    }
    st.cmd = c;
    st.err = false;
    st.err_code = 0;
    st.phase = PH_DONE;
    st.len = 0;

    const char *fmt = fs_format(c);
    if (fmt) {
        if ((c == CMD_TRUNC || c == CMD_SYNC) && !repo_file.open) {
            fail(REPO_ERR_NO_FILE);
            return;
        }
        if (c == CMD_RESET || c == CMD_READDIR || c == CMD_FILELIST || c == CMD_OPEN || c == CMD_GETCONFIG) {
            st.rec_len = st.rec_pos = 0;            // the old directory stream ends here
        }
        if (c == CMD_READDIR || c == CMD_FILELIST || c == CMD_GETCONFIG) {
            st.dir_cmd = c;
        }
        if (c == CMD_NEXT && st.dir_cmd) {
            st.cmd = st.dir_cmd;                    // status byte 1 shows 41h/42h after NEXT, as the Unicard
        }
        if (*fmt) want_params(fmt); else post(c);
        return;
    }

    struct tm t;
    switch (c) {
    case CMD_ASCII:                     // names are always KOI-8cs2, contents never converted
    case CMD_STORNO:
        break;
    case CMD_SHASCII:                   // Sharp only, not on the DPI
        fail(REPO_ERR_NOT_IMPLEMENTED);
        break;
    case CMD_REV: {
        static const char text[] = DPI_BOARD_NAME " v" DPI_VERSION_TEXT;    // "DPI-1 v0.4.0" + 0Dh
        uint8_t n = sizeof(text) - 1;
        memcpy(st.buf, text, n);
        st.buf[n++] = 0x0D;
        output(n);
        break;
    }
    case CMD_REVD:
        st.buf[0] = DPI_VERSION_MAJOR;
        st.buf[1] = DPI_VERSION_MINOR;
        st.buf[2] = 'D';
        st.buf[3] = DPI_BOARD_REVD;
        output(4);
        break;
    case CMD_BOOT:                      // core 0 pulls /RTL
        boot_request = true;
        break;
    case CMD_INTCALLER:                 // no interrupt sources on the DPI
        st.buf[0] = 0;
        output(1);
        break;
    case CMD_RTCSETD:
    case CMD_RTCSETT:
        want_params("BBB");
        break;
    case CMD_SEEK:
        want_params("BBBBB");
        break;
    case CMD_TELL:
    case CMD_SIZE: {
        if (!repo_file.open) { fail(REPO_ERR_NO_FILE); break; }
        uint32_t v = c == CMD_TELL ? repo_file.pos : repo_file.size;
        st.buf[0] = (uint8_t)v;
        st.buf[1] = (uint8_t)(v >> 8);
        st.buf[2] = (uint8_t)(v >> 16);
        st.buf[3] = (uint8_t)(v >> 24);
        output(4);
        break;
    }
    case CMD_RTCGETD:
        if (!rtc_get(&t)) { fail(REPO_ERR_BAD_PARAM); break; }
        st.buf[0] = (uint8_t)t.tm_mday;
        st.buf[1] = (uint8_t)(t.tm_mon + 1);
        st.buf[2] = (uint8_t)(t.tm_year - 80);
        output(3);
        break;
    case CMD_RTCGETT:
        if (!rtc_get(&t)) { fail(REPO_ERR_BAD_PARAM); break; }
        st.buf[0] = (uint8_t)t.tm_hour;
        st.buf[1] = (uint8_t)t.tm_min;
        st.buf[2] = (uint8_t)t.tm_sec;
        output(3);
        break;
    case CMD_INFO:                      // as MZPico INFO: revision, board, flash MB, features, free heap (0)
        memset(st.buf, 0, 16);
        st.buf[0] = 1;
        st.buf[1] = DPI_BOARD_REVD;
        st.buf[2] = (uint8_t)(PICO_FLASH_SIZE_BYTES >> 20);
        st.buf[3] = (repo_wifi_state() != 6 ? 0x01 : 0x00) | repo_net_features();   // 01h Wi-Fi, 08h NET
        output(16);
        break;
    case CMD_WIFISTATUS:                // MZPico extension: 0 init .. 3 connected .. 6 not supported
        st.buf[0] = repo_wifi_state();
        output(1);
        break;
    default:
        fail(REPO_ERR_NOT_IMPLEMENTED);
    }
}

// ---- the data port ----

static bool page_failed;        // the last page request failed: the waiting byte gets an error instead of a retry

static inline bool __not_in_flash_func(in_page)(uint32_t pos) {
    return repo_file.valid && pos >= repo_file.page_pos && pos < repo_file.page_pos + REPO_PAGE;
}

// One byte to the open file. false = the page is not here: core 0 must load it first, write the byte again later.
static bool __not_in_flash_func(file_putc)(uint8_t v) {
    if (!(repo_file.mode & 0x02)) {     // opened for reading only
        fail(REPO_ERR_NO_FILE);
        return true;
    }
    uint32_t pos = repo_file.pos;
    if (!in_page(pos)) {
        if (page_failed) {
            page_failed = false;
            fail(REPO_ERR_FATFS);
            return true;
        }
        post(REPO_REQ_PAGE);
        return false;
    }
    uint32_t off = pos - repo_file.page_pos;
    repo_file.page[off] = v;
    if (off + 1 > repo_file.page_len) repo_file.page_len = off + 1;
    repo_file.dirty = true;
    repo_file.pos = pos + 1;
    if (repo_file.pos > repo_file.size) repo_file.size = repo_file.pos;
    st.cmd = 0xF1;                      // INTPUTC, as the Unicard shows it in status byte 1
    st.err = false;
    return true;
}

// false = deferred (the byte waits for a page)
static bool __not_in_flash_func(data_out)(uint8_t v) {
    st.sts_pos = 0;
    if (st.phase != PH_PARAMRQ) {
        if (repo_file.open) {
            return file_putc(v);
        }
        // nothing takes the byte. After refused parameters (TCPSEND over 252 bytes) the rest of them would overwrite
        // the error with 4 here: the first error stays (2026-10-16, SAPIemu records)
        if (!st.err) fail(REPO_ERR_NO_FILE);
        return true;
    }
    char f = st.fmt[st.fmt_pos];
    if (f == 'B') {
        st.buf[st.len++] = v;
        st.count--;
        st.fmt_pos++;
    } else if (f == 'X') {              // TCPSEND: WORD length (bit 15 = push now), then that many bytes
        st.buf[st.len++] = v;
        st.count--;
        if (st.len >= 2) {
            uint16_t n = (uint16_t)((st.buf[0] | st.buf[1] << 8) & 0x7FFF);
            if (n > 252) {              // the Unicard read past its buffer here (unicard.md Q9)
                fail(REPO_ERR_BAD_PARAM);
                return true;
            }
            if (st.len >= 2u + n) st.fmt_pos++;
        }
    } else {                            // 'S'
        if (v >= 0x20) {
            st.buf[st.len++] = v;
            st.count--;
        } else {
            st.buf[st.len++] = 0;       // any byte < 20h ends the string
            st.fmt_pos++;
        }
    }
    st.err = false;
    if (st.count == 0) {                // parameters do not fit
        fail(REPO_ERR_OVERFLOW);
        return true;
    }
    if (st.fmt[st.fmt_pos] == 0) {      // all parameters are in: run the command
        st.phase = PH_DONE;
        run_params();
    }
    return true;
}

// *retry = true: a request went to core 0 and the same read must be done again when it is back
static uint8_t __not_in_flash_func(data_in)(bool *retry) {
    *retry = false;
    st.sts_pos = 0;
    if (st.phase == PH_DOUTRQ) {
        uint8_t v = st.buf[st.out_pos++];
        if (--st.count == 0) {
            st.phase = PH_DONE;
        }
        st.err = false;
        return v;
    }
    if (st.rec_pos < st.rec_len) {      // directory record
        uint8_t v = st.rec[st.rec_pos++];
        if (st.rec_pos == st.rec_len) { // the whole record is read: core 0 loads the next one meanwhile
            st.rec_len = st.rec_pos = 0;
            post(REPO_REQ_DIRNEXT);
        }
        st.err = false;
        return v;
    }
    if (repo_file.open) {               // file
        if (!(repo_file.mode & 0x01)) {
            fail(REPO_ERR_NO_FILE);     // opened for writing only
            return 0x00;
        }
        uint32_t pos = repo_file.pos;
        st.cmd = 0xF0;                  // INTGETC
        st.err = false;
        if (pos >= repo_file.size) {    // at the end: 00, no error, the EOF bit tells it
            return 0x00;
        }
        if (!in_page(pos) || pos >= repo_file.page_pos + repo_file.page_len) {
            if (page_failed) {
                page_failed = false;
                fail(REPO_ERR_FATFS);
                return 0x00;
            }
            post(REPO_REQ_PAGE);
            *retry = true;
            return 0x00;
        }
        repo_file.pos = pos + 1;
        return repo_file.page[pos - repo_file.page_pos];
    }
    fail(REPO_ERR_NO_FILE);             // nothing to read
    return 0x00;
}

static uint8_t __not_in_flash_func(status)(void) {
    uint8_t v;
    switch (st.sts_pos) {
    case 0:
        v = st.flags;
        if (repo_file.open) {
            if (repo_file.mode & 0x01) v |= REPO_ST_FILE_READ;
            if (repo_file.mode & 0x02) v |= REPO_ST_FILE_WRITE;
            if (repo_file.pos >= repo_file.size) v |= REPO_ST_EOF;
        }
        if (st.phase == PH_PARAMRQ) v |= REPO_ST_PARAMRQ;
        if (st.phase == PH_DOUTRQ) v |= REPO_ST_DOUTRQ;
        if (st.phase == PH_PROGRESS) v |= REPO_ST_IN_PROGRESS;
        if (st.err) v |= REPO_ST_ERROR;
        break;
    case 1:
        v = st.cmd;
        break;
    case 2:
        if (st.err) v = st.err_code;
        else if (st.phase == PH_PARAMRQ || st.phase == PH_DOUTRQ) v = st.count;
        else if (st.rec_len) v = (uint8_t)(st.rec_len - st.rec_pos);
        else v = 0;
        break;
    case 3:
        v = st.ff_res;
        break;
    default:
        return 0x00;                    // past the 4 bytes: 00 until the pointer is rewound
    }
    st.sts_pos++;
    return v;
}

// false = deferred: the byte needs a page from core 0, write it again when the request is done
static bool __not_in_flash_func(do_write)(uint8_t offset, uint8_t value) {
    if (offset) return data_out(value);
    command(value);
    return true;
}

// ---- core 0: the request ----

void __attribute__((weak)) repo_fs_execute(const repo_req_t *r, repo_res_t *res) {
    (void)r;
    memset(res, 0, sizeof(*res));
    res->err_code = REPO_ERR_NOT_IMPLEMENTED;
}

void repo_service(void) {
    if (!busy) {
        return;
    }
    static repo_res_t res;
    repo_fs_execute(&req, &res);        // FatFs, without the lock: core 1 only waits meanwhile

    dpi_lock(&lock);
    st.ff_res = res.ff_res;
    st.flags = res.flags;
    if (!(res.flags & REPO_ST_DIR)) {
        st.dir_cmd = 0;
    }
    bool dir_request = req.cmd == CMD_READDIR || req.cmd == CMD_FILELIST || req.cmd == CMD_NEXT ||
                       req.cmd == REPO_REQ_DIRNEXT || req.cmd == CMD_RESET || req.cmd == CMD_OPEN ||
                       req.cmd == CMD_GETCONFIG;
    if (dir_request) {                  // the directory stream is whatever core 0 says now (empty at the end)
        st.rec_len = res.err_code ? 0 : res.rec_len;
        st.rec_pos = 0;
        if (st.rec_len) memcpy(st.rec, res.data, st.rec_len);
    }
    if (req.cmd == REPO_REQ_PAGE) {     // the waiting byte: retried, or failed if the page could not be loaded
        page_failed = res.err_code != 0;
    } else if (res.pending) {
        st.phase = PH_PROGRESS;         // goes on in the background, repo_complete() ends it
        st.err = false;
    } else if (res.err_code) {
        fail(res.err_code);
    } else if (res.out_len) {
        memcpy(st.buf, res.data, res.out_len);
        output(res.out_len);
    }
    busy = false;
    dpi_unlock(&lock);
}

void repo_complete(uint8_t err, const uint8_t *data, uint16_t len) {
    dpi_lock(&lock);
    if (st.phase == PH_PROGRESS) {
        if (err) {
            fail(err);
        } else if (len) {
            memcpy(st.buf, data, len);
            output(len);
        } else {
            st.phase = PH_DONE;
        }
    }
    dpi_unlock(&lock);
}

bool repo_take_cancel(void) {
    if (!cancel) return false;
    cancel = false;
    return true;
}

// ---- access (core 1 handlers, and the console on core 0) ----

uint8_t __not_in_flash_func(repo_in)(uint8_t offset) {
    while (true) {
        dpi_lock(&lock);
        if (!busy) {
            bool retry = false;
            uint8_t v = offset ? data_in(&retry) : status();
            dpi_unlock(&lock);
            if (!retry) {
                return v;
            }
            continue;                   // a page is being loaded: wait for it, then read again
        }
        dpi_unlock(&lock);
        if (get_core_num() == 0) {
            repo_service();             // the console waits for itself
        } else {
            tight_loop_contents();      // core 1: the Z80 is held by RDY until core 0 is done
        }
    }
}

// The Z80 waits in the OUT (DEVIO_WRITE_WAIT) until this returns: a write that needs a page waits for core 0 here.
void __not_in_flash_func(repo_out)(uint8_t offset, uint8_t value) {
    while (true) {
        dpi_lock(&lock);
        if (!busy) {
            bool done = do_write(offset, value);
            dpi_unlock(&lock);
            if (done) {
                return;                 // a command that went to core 0 is done there while the Z80 goes on
            }
        } else {
            dpi_unlock(&lock);
        }
        if (get_core_num() == 0) {
            repo_service();             // the console waits for itself
        } else {
            tight_loop_contents();      // core 1: the Z80 is held by RDY until core 0 is done
        }
    }
}

static uint8_t __not_in_flash_func(port_read)(uint8_t port) {
    return repo_in((uint8_t)(port - base));
}

static void __not_in_flash_func(port_write)(uint8_t port, uint8_t data) {
    repo_out((uint8_t)(port - base), data);
}

void repo_debug(uint32_t out[4]) {
    out[0] = busy;
    out[1] = req.cmd;
    out[2] = 0;
    out[3] = 0;
}

bool repo_take_boot_request(void) {
    if (!boot_request) {
        return false;
    }
    boot_request = false;
    return true;
}

void repo_init(uint8_t base_port) {
    if (!aon_timer_is_running()) {      // no time yet (NTP comes later): 1.1.1980 00:00:00 as the Unicard
        struct tm t = {.tm_year = 80, .tm_mon = 0, .tm_mday = 1};
        aon_timer_start_calendar(&t);
    }
    memset(&st, 0, sizeof(st));
    base = base_port;
    devio_map(base, (uint8_t)(base + 1), port_read, port_write, DEVIO_WRITE_WAIT);   // OUT waits as the Unicard
}
