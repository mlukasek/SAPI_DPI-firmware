// Repository API core (step 13c), see repo.h and docs/unicard.md
//
// The protocol is a small state machine:
//   OUT command   -> the command either finishes at once, or wants parameters (phase PARAMRQ), or has output
//                    ready (phase DOUTRQ)
//   OUT data      -> one parameter byte (B = byte, S = string ended by any byte < 20h); the last one runs it
//   IN data       -> next output byte; after the last one the phase is DONE
//   IN status     -> 4 status bytes (master, command, count or error code, FatFs result), then 00
// Every command write and every data access rewinds the status pointer.

#include <string.h>
#include <time.h>

#include "pico/stdlib.h"
#include "pico/aon_timer.h"
#include "hardware/sync.h"
#include "devio.h"
#include "repo.h"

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
#define CMD_RTCSETD   0x60
#define CMD_RTCSETT   0x61
#define CMD_RTCGETD   0x62
#define CMD_RTCGETT   0x63
#define CMD_INFO      0x95

static struct {
    uint8_t phase;
    uint8_t cmd;
    bool err;
    uint8_t err_code;
    uint8_t ff_res;             // last FatFs result (from step 13d on)
    uint8_t sts_pos;            // next status byte 0..3, 4 = past the end
    const char *fmt;            // parameter format of the running command
    uint8_t fmt_pos;
    uint8_t buf[256];           // parameters, then the output
    uint16_t len;               // parameter bytes stored
    uint8_t count;              // PARAMRQ: free space left; DOUTRQ: output bytes left
    uint8_t out_pos;
} st;

static uint8_t base;
static spin_lock_t *lock;
static volatile bool boot_request;

// ---- helpers ----

static void __not_in_flash_func(fail)(uint8_t code) {
    st.err = true;
    st.err_code = code;
    st.phase = PH_DONE;
}

static void output(uint8_t n) {
    st.phase = PH_DOUTRQ;
    st.out_pos = 0;
    st.count = n;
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
    struct tm t;
    switch (c) {
    case CMD_RESET:                     // files and directories come in step 13d
    case CMD_ASCII:                     // names are always KOI-8cs2, contents never converted
    case CMD_STORNO:
        break;
    case CMD_SHASCII:                   // Sharp only, not on the DPI
        fail(REPO_ERR_NOT_IMPLEMENTED);
        break;
    case CMD_REV: {
        static const char text[] = "DPI-1L v";
        uint8_t n = 0;
        memcpy(st.buf, text, sizeof(text) - 1);
        n = sizeof(text) - 1;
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
    if (st.phase != PH_PARAMRQ) {       // no open file yet (step 13d)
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
    if (st.phase != PH_DOUTRQ) {        // nothing to read (files: step 13d)
        fail(REPO_ERR_NO_FILE);
        return 0x00;
    }
    uint8_t v = st.buf[st.out_pos++];
    if (--st.count == 0) {
        st.phase = PH_DONE;
    }
    st.err = false;
    return v;
}

static uint8_t __not_in_flash_func(status)(void) {
    uint8_t v;
    switch (st.sts_pos) {
    case 0:
        v = 0;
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

// ---- access, under the lock (core 1 handlers and the console on core 0) ----

uint8_t __not_in_flash_func(repo_in)(uint8_t offset) {
    uint32_t save = spin_lock_blocking(lock);
    uint8_t v = offset ? data_in() : status();
    spin_unlock(lock, save);
    return v;
}

void __not_in_flash_func(repo_out)(uint8_t offset, uint8_t value) {
    uint32_t save = spin_lock_blocking(lock);
    if (offset) data_out(value); else command(value);
    spin_unlock(lock, save);
}

static uint8_t __not_in_flash_func(port_read)(uint8_t port) {
    return repo_in((uint8_t)(port - base));
}

static void __not_in_flash_func(port_write)(uint8_t port, uint8_t data) {
    repo_out((uint8_t)(port - base), data);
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
