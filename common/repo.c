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
// Requests to core 0 (step 13d): while one is pending ('busy'), a Z80 read of our ports waits in the handler (the
// Z80 is held by RDY anyway), Z80 writes are queued and run when the answer is in. Core 1 never touches FatFs.

#include <string.h>
#include <time.h>

#include "pico/stdlib.h"
#include "pico/aon_timer.h"
#include "pico/platform.h"
#include "hardware/sync.h"
#include "devio.h"
#include "repo.h"
#include "repo_fs.h"

enum { PH_DONE, PH_PARAMRQ, PH_DOUTRQ };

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
};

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
static repo_req_t req;

#define QUEUE 64                // Z80 writes that came while busy
static struct { uint8_t offset, value; } queue[QUEUE];
static uint8_t q_head, q_tail;

static uint8_t base;
static spin_lock_t *lock;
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
    st.cmd = c;
    st.err = false;
    st.err_code = 0;
    st.phase = PH_DONE;
    st.len = 0;

    const char *fmt = fs_format(c);
    if (fmt) {
        if (c == CMD_RESET || c == CMD_READDIR || c == CMD_FILELIST) {
            st.rec_len = st.rec_pos = 0;            // the old directory stream ends here
        }
        if (c == CMD_READDIR || c == CMD_FILELIST) {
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
        static const char text[] = "DPI-1L v";
        uint8_t n = sizeof(text) - 1;
        memcpy(st.buf, text, n);
        st.buf[n++] = (uint8_t)('0' + DPI_VERSION_MAJOR);
        st.buf[n++] = '.';
        st.buf[n++] = (uint8_t)('0' + DPI_VERSION_MINOR);
        st.buf[n++] = 0x0D;
        output(n);
        break;
    }
    case CMD_REVD:
        st.buf[0] = DPI_VERSION_MAJOR;
        st.buf[1] = DPI_VERSION_MINOR;
        st.buf[2] = 'D';
        st.buf[3] = DPI_BOARD;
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
        st.buf[1] = DPI_BOARD;
        st.buf[2] = (uint8_t)(PICO_FLASH_SIZE_BYTES >> 20);
        st.buf[3] = 0x01;               // Wi-Fi present (NET 08h comes with step 14)
        output(16);
        break;
    default:
        fail(REPO_ERR_NOT_IMPLEMENTED);
    }
}

static void __not_in_flash_func(data_out)(uint8_t v) {
    st.sts_pos = 0;
    if (st.phase != PH_PARAMRQ) {       // no open file yet (step 13d, part 2)
        fail(REPO_ERR_NO_FILE);
        return;
    }
    char f = st.fmt[st.fmt_pos];
    if (f == 'B') {
        st.buf[st.len++] = v;
        st.count--;
        st.fmt_pos++;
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
        return;
    }
    if (st.fmt[st.fmt_pos] == 0) {      // all parameters are in: run the command
        st.phase = PH_DONE;
        run_params();
    }
}

static uint8_t __not_in_flash_func(data_in)(void) {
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
    fail(REPO_ERR_NO_FILE);             // nothing to read (files: step 13d, part 2)
    return 0x00;
}

static uint8_t __not_in_flash_func(status)(void) {
    uint8_t v;
    switch (st.sts_pos) {
    case 0:
        v = st.flags;
        if (st.phase == PH_PARAMRQ) v |= REPO_ST_PARAMRQ;
        if (st.phase == PH_DOUTRQ) v |= REPO_ST_DOUTRQ;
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

static void __not_in_flash_func(do_write)(uint8_t offset, uint8_t value) {
    if (offset) data_out(value); else command(value);
}

// writes that came while busy, in order, until one of them is a request again (called under the lock)
static void run_queue(void) {
    while (!busy && q_head != q_tail) {
        do_write(queue[q_tail].offset, queue[q_tail].value);
        q_tail = (uint8_t)((q_tail + 1) % QUEUE);
    }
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
    repo_fs_execute(&req, &res);        // FatFs, without the lock: core 1 only waits or queues meanwhile

    uint32_t save = spin_lock_blocking(lock);
    st.ff_res = res.ff_res;
    st.flags = res.flags;
    if (!(res.flags & REPO_ST_DIR)) {
        st.dir_cmd = 0;
    }
    bool dir_request = req.cmd == CMD_READDIR || req.cmd == CMD_FILELIST || req.cmd == CMD_NEXT ||
                       req.cmd == REPO_REQ_DIRNEXT || req.cmd == CMD_RESET;
    if (dir_request) {                  // the directory stream is whatever core 0 says now (empty at the end)
        st.rec_len = res.err_code ? 0 : res.rec_len;
        st.rec_pos = 0;
        if (st.rec_len) memcpy(st.rec, res.data, st.rec_len);
    }
    if (res.err_code) {
        fail(res.err_code);
    } else if (res.out_len) {
        memcpy(st.buf, res.data, res.out_len);
        output(res.out_len);
    }
    busy = false;
    run_queue();
    spin_unlock(lock, save);
}

// ---- access (core 1 handlers, and the console on core 0) ----

uint8_t __not_in_flash_func(repo_in)(uint8_t offset) {
    while (true) {
        uint32_t save = spin_lock_blocking(lock);
        if (!busy) {
            uint8_t v = offset ? data_in() : status();
            spin_unlock(lock, save);
            return v;
        }
        spin_unlock(lock, save);
        if (get_core_num() == 0) {
            repo_service();             // the console waits for itself
        } else {
            tight_loop_contents();      // core 1: the Z80 is held by RDY until core 0 is done
        }
    }
}

void __not_in_flash_func(repo_out)(uint8_t offset, uint8_t value) {
    uint32_t save = spin_lock_blocking(lock);
    if (busy || q_head != q_tail) {
        uint8_t next = (uint8_t)((q_head + 1) % QUEUE);
        if (next != q_tail) {           // full: the write is lost (a Z80 program must read status meanwhile)
            queue[q_head].offset = offset;
            queue[q_head].value = value;
            q_head = next;
        }
    } else {
        do_write(offset, value);
    }
    spin_unlock(lock, save);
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
    out[2] = q_head;
    out[3] = q_tail;
}

bool repo_take_boot_request(void) {
    if (!boot_request) {
        return false;
    }
    boot_request = false;
    return true;
}

void repo_init(uint8_t base_port) {
    lock = spin_lock_init(spin_lock_claim_unused(true));
    if (!aon_timer_is_running()) {      // no time yet (NTP comes later): 1.1.1980 00:00:00 as the Unicard
        struct tm t = {.tm_year = 80, .tm_mon = 0, .tm_mday = 1};
        aon_timer_start_calendar(&t);
    }
    memset(&st, 0, sizeof(st));
    base = base_port;
    devio_map(base, (uint8_t)(base + 1), port_read, port_write);
}
