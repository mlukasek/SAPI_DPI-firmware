// Floppy controllers with DMA (FDC-1, MFC-1A), see fdc.h.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "devio.h"
#include "dpi_lock.h"
#include "config.h"
#include "ini.h"
#include "bm.h"
#include "dpi_bus.h"
#include "pool.h"
#include "sdhealth.h"
#include "shell.h"
#include "fdc.h"

#define DRIVES 4
#define LAST_TRACK 83                   // the head of a real drive stops about here
#define UART_CHARS_MAX_US 5000u         // a session waits at most this for a gap in the characters (bm.h)
#define RUNNING_MAX_US 300000u          // just after a reset: SAPI counts as running 200 ms after /RES (dpi_bus.h)

// the plain image formats, by size (SAPIemu src/chips/floppy.cpp): C = track, H = head, R = 1..spt
typedef struct {
    const char *name;
    uint32_t size;
    uint8_t tracks, heads, spt, n;
    bool mfm;
    uint16_t kbps;
} geom_t;

static const geom_t geoms[] = {
    {"8\" SS SD 77x26x128", 256256, 77, 1, 26, 0, false, 250},
    {"3.5\" DS HD 80x2x18x512", 1474560, 80, 2, 18, 2, true, 500},
    {"5.25\" DS HD 80x2x15x512", 1228800, 80, 2, 15, 2, true, 500},
    {"DS DD 80x2x9x512", 737280, 80, 2, 9, 2, true, 250},
    {"5.25\" DS DD 40x2x9x512", 368640, 40, 2, 9, 2, true, 250},
    {"SAPI-1.5 DS DD 40x2x16x256", 327680, 40, 2, 16, 1, true, 250},
    {"SAPI-1.5 SS DD 40x1x16x256", 163840, 40, 1, 16, 1, true, 250},
};

typedef struct {
    FIL fil;
    bool open, wp;
    const geom_t *g;
    char path[80];                      // "0:/FDC/X.IMG"
    volatile uint8_t track;             // where the head is (core 1 steps it)
} drive_t;

enum { PH_CMD, PH_EXEC, PH_RESULT };
enum { OP_READ, OP_WRITE, OP_READ_ID, OP_FORMAT, OP_READ_TRACK };

// ST0 interrupt codes, status bits (8272)
static const uint8_t IC_NORMAL = 0x00, IC_ABNORMAL = 0x40, IC_INVALID = 0x80, IC_READY = 0xC0;
static const uint8_t ST0_SE = 0x20, ST0_EC = 0x10, ST0_NR = 0x08;
static const uint8_t ST1_EN = 0x80, ST1_DE = 0x20, ST1_OR = 0x10, ST1_ND = 0x04, ST1_NW = 0x02, ST1_MA = 0x01;
static const uint8_t ST2_CM = 0x40, ST2_WC = 0x10, ST2_BC = 0x02;

typedef struct {
    bool mfc;                           // MFC-1A, else FDC-1
    const char *name, *section;
    dpi_lock_t lock;
    // 8257 (core 1; core 0 for the DMA, under the lock)
    uint16_t addr[4], count[4];         // count with the cycle bits 15-14 (01 write to memory, 10 read from it)
    uint8_t mode, status;
    bool flip;                          // the next byte of an address or count is the high one
    // 8272 (core 1, the lock)
    int phase;
    uint8_t cmd[9];
    int cmd_n, cmd_len;
    uint8_t res[7];
    int res_n, res_pos;
    uint8_t srt, hut, hlt;
    bool nd;                            // non-DMA mode (SPECIFY): not emulated, said once
    uint8_t pcn[4], seek_busy;
    bool pend[4], last_ready[4];
    uint8_t pend_st0[4], pend_pcn[4];
    bool in_reset;
    volatile uint32_t gen;              // + 1 at each reset: a job of core 0 from before goes nowhere
    volatile bool job;                  // a command for core 0
    // the board: FDC-1 0Eh (ctrl) and 0Fh (motors); MFC-1A 0Fh (ctrl)
    uint8_t ctrl, motors;
    // core 0
    drive_t drv[DRIVES];
    uint8_t buf[512];
    char folder[48];
    uint32_t commands, sectors_read, sectors_written, formats, dma_bytes, bus_us_max, errors, overruns;
    char last_error[80];
} fdc_t;

static fdc_t *f;

// ---- the drives as the chip sees them (core 1 and core 0) ----

static inline bool drives_on(void) {
    return !f->mfc || (f->ctrl & 0x40);
}

// FDC-1: the unit of the command (DS1 DS0); MFC-1A: the drive of register 0Fh, the chip's DS not used
static drive_t *drive_of(int unit) {
    if (!f->mfc) return &f->drv[unit & 3];
    return drives_on() ? &f->drv[f->ctrl & 3] : NULL;
}

// FDC-1: RDY grounded (Consul 7113 cable), every unit ready; MFC-1A: the selected drive with a disk
static bool ready(int unit) {
    if (!f->mfc) return true;
    drive_t *d = drive_of(unit);
    return d && d->open;
}

// ---- 8257 (core 1, the lock) ----

static uint8_t dma_read(int reg) {
    if (reg & 8) {                      // status: TC bits cleared by the read, the update flag stays
        uint8_t v = f->status;
        f->status &= 0x10;
        return v;
    }
    uint16_t v = (reg & 1) ? f->count[(reg >> 1) & 3] : f->addr[(reg >> 1) & 3];
    uint8_t b = f->flip ? (uint8_t)(v >> 8) : (uint8_t)v;
    f->flip = !f->flip;
    return b;
}

static void dma_write(int reg, uint8_t v) {
    if (reg & 8) {
        f->mode = v;
        f->flip = false;
        return;
    }
    int n = (reg >> 1) & 3;
    for (int pass = 0; pass < 2; pass++) {
        int k = pass ? 3 : n;           // autoload: a write to channel 2 also goes to channel 3
        if (pass && !(n == 2 && (f->mode & 0x80))) break;
        uint16_t *r = (reg & 1) ? &f->count[k] : &f->addr[k];
        *r = f->flip ? (uint16_t)((*r & 0x00FF) | (v << 8)) : (uint16_t)((*r & 0xFF00) | v);
    }
    f->flip = !f->flip;
}

// ---- 8272 (core 1, the lock) ----

static int command_length(uint8_t c) {
    switch (c & 0x1F) {
    case 0x02: case 0x05: case 0x06: case 0x09: case 0x0C: case 0x11: case 0x19: case 0x1D: return 9;
    case 0x03: case 0x0F: return 3;
    case 0x04: case 0x07: case 0x0A: return 2;
    case 0x0D: return 6;
    default: return 1;                  // SENSE INTERRUPT STATUS, invalid
    }
}

// The RESET pin (pin = true: from the program, 0Eh D2 or the MFC-1A D5): the polling then reports the ready units
// (ready changed, one SENSE INTERRUPT STATUS each). Else (the DPI starts, SAPI /RES, which the board does not take
// to the pin): no such reports. Left over, they came before a seek's own status and FORM6 waited for ever for the
// drive busy bit of its RECALIBRATE (2026-10-19). SPECIFY stays.
static void chip_reset(bool pin) {
    f->phase = PH_CMD;
    f->cmd_n = f->cmd_len = 0;
    f->res_n = f->res_pos = 0;
    for (int u = 0; u < 4; u++) {
        f->pend[u] = false;
        f->last_ready[u] = pin ? false : ready(u);
        f->pcn[u] = 0;
    }
    f->seek_busy = 0;
    f->job = false;
    f->gen++;
}

static uint8_t msr(void) {
    if (f->in_reset) return 0x00;
    uint8_t v = (uint8_t)(f->seek_busy & 0x0F);
    if (f->phase == PH_CMD) v |= 0x80;
    else if (f->phase == PH_RESULT) v |= 0xD0;      // RQM, DIO, CB
    else v |= 0x10;                     // executing: busy, no RQM (never RQM + CB without DIO: ECBIF8 halts then)
    return v;
}

static void result(const uint8_t *r, int n) {
    memcpy(f->res, r, (size_t)n);
    f->res_n = n;
    f->res_pos = 0;
    f->phase = PH_RESULT;
}

static void set_int(uint8_t st0, uint8_t pcn) {
    int u = st0 & 3;
    f->pend[u] = true;
    f->pend_st0[u] = st0;
    f->pend_pcn[u] = pcn;
}

static void poll_ready(void) {
    for (int u = 0; u < 4; u++) {
        if (f->pend[u]) continue;       // a pending status stays, the change is seen after it is read (MAME)
        bool r = ready(u);
        if (r == f->last_ready[u]) continue;
        f->last_ready[u] = r;
        set_int((uint8_t)(IC_READY | (r ? 0 : ST0_NR) | u), f->pcn[u]);
    }
}

// SEEK and RECALIBRATE end at once (fast): the status waits for SENSE INTERRUPT STATUS
static void seek(int u, int target, bool recal) {
    uint8_t hd = (uint8_t)(f->cmd[1] & 4);
    f->seek_busy |= (uint8_t)(1 << u);
    f->pend[u] = false;
    if (!ready(u)) {
        set_int((uint8_t)(IC_ABNORMAL | ST0_SE | ST0_NR | hd | u), f->pcn[u]);
        return;
    }
    drive_t *d = drive_of(u);
    if (recal) {
        f->pcn[u] = 0;
        if (!d) {                       // no TRACK 0 signal: equipment check after 77 steps
            set_int((uint8_t)(IC_ABNORMAL | ST0_SE | ST0_EC | hd | u), 0);
            return;
        }
        d->track = 0;
        set_int((uint8_t)(IC_NORMAL | ST0_SE | hd | u), 0);
        return;
    }
    int t = d ? d->track + (target - f->pcn[u]) : 0;
    if (d) d->track = (uint8_t)(t < 0 ? 0 : t > LAST_TRACK ? LAST_TRACK : t);
    f->pcn[u] = (uint8_t)target;
    set_int((uint8_t)(IC_NORMAL | ST0_SE | hd | u), f->pcn[u]);
}

static void command(void) {
    uint8_t c0 = f->cmd[0];
    int u = f->cmd[1] & 3;
    f->commands++;
    switch (c0 & 0x1F) {
    case 0x03:                          // SPECIFY
        f->srt = (uint8_t)(f->cmd[1] >> 4);
        f->hut = (uint8_t)(f->cmd[1] & 15);
        f->hlt = (uint8_t)(f->cmd[2] >> 1);
        f->nd = (f->cmd[2] & 1) != 0;
        return;
    case 0x04: {                        // SENSE DRIVE STATUS
        drive_t *d = drive_of(u);
        uint8_t st3 = (uint8_t)(f->cmd[1] & 7);
        if (ready(u)) st3 |= 0x20;
        if (d && d->track == 0) st3 |= 0x10;
        if (d && d->open && d->wp) st3 |= 0x40;
        if (d && d->open && d->g->heads > 1) st3 |= 0x08;
        result(&st3, 1);
        return;
    }
    case 0x07:                          // RECALIBRATE
        seek(u, 0, true);
        return;
    case 0x0F:                          // SEEK
        seek(u, f->cmd[2], false);
        return;
    case 0x08: {                        // SENSE INTERRUPT STATUS: the lowest unit first
        int k = 0;
        while (k < 4 && !f->pend[k]) k++;
        if (k == 4) {
            uint8_t r = IC_INVALID;
            result(&r, 1);
            return;
        }
        f->pend[k] = false;
        uint8_t r[2] = {f->pend_st0[k], f->pend_pcn[k]};
        if ((r[0] & 0xC0) != IC_READY) f->seek_busy &= (uint8_t)~(1 << k);
        result(r, 2);
        return;
    }
    case 0x02: case 0x05: case 0x06: case 0x09: case 0x0A: case 0x0C: case 0x0D:
        f->phase = PH_EXEC;             // core 0: the disk and the DMA (fdc_poll)
        f->job = true;
        return;
    default: {                          // SCAN and the rest: invalid
        uint8_t r = IC_INVALID;
        result(&r, 1);
        return;
    }
    }
}

static uint8_t chip_read(int a0) {
    if (f->in_reset) return 0x00;
    if (f->phase == PH_CMD) poll_ready();
    if (!a0) return msr();
    if (f->phase != PH_RESULT) return 0xFF;
    uint8_t v = f->res[f->res_pos++];
    if (f->res_pos >= f->res_n) f->phase = PH_CMD;
    return v;
}

static void chip_write(int a0, uint8_t v) {
    if (f->in_reset || !a0 || f->phase != PH_CMD) return;
    poll_ready();
    if (f->cmd_n == 0) f->cmd_len = command_length(v);
    f->cmd[f->cmd_n++] = v;
    if (f->cmd_n >= f->cmd_len) {
        f->cmd_n = 0;
        command();
    }
}

static void set_reset(bool on) {
    if (on == f->in_reset) return;
    f->in_reset = on;
    chip_reset(true);                   // held in reset, or released: the chip starts from idle
}

// ---- the ports (core 1) ----

static uint8_t __not_in_flash_func(fdc_read)(uint8_t port) {
    uint8_t v = 0xFF;
    dpi_lock(&f->lock);
    if (port <= 0x0B) v = dma_read(port & 15);
    else if (port <= 0x0D) v = chip_read(port & 1);
    else if (port == 0x0E) {            // FDC-1B: SA2 of the drive in D1 D0 of 0Eh (D1 = 8", D0 = DD)
        drive_t *d = &f->drv[f->ctrl & 3];
        uint8_t sa2 = 2;                // no disk: 8" SD
        if (d->open) sa2 = (uint8_t)(((d->g->kbps == 500 || !d->g->mfm) ? 2 : 0) | (d->g->mfm ? 1 : 0));
        v = (uint8_t)(0xFC | sa2);
    }
    dpi_unlock(&f->lock);
    return v;
}

static void __not_in_flash_func(fdc_write)(uint8_t port, uint8_t v) {
    dpi_lock(&f->lock);
    if (port <= 0x0B) {
        dma_write(port & 15, v);
    } else if (port <= 0x0D) {
        chip_write(port & 1, v);
    } else if (!f->mfc && port == 0x0E) {       // FDC-1B: D2 reset of the 8272, D3 INT enable, D1 D0 SA2 drive
        f->ctrl = v;
        set_reset((v & 0x04) != 0);
    } else if (!f->mfc) {                       // 0Fh: motors M3-M0, head load H3-H0
        f->motors = v;
    } else if (port == 0x0F) {                  // MFC-1A: D5 reset (level), D6 drives on, D1 D0 drive
        f->ctrl = v;
        set_reset((v & 0x20) != 0);
    }
    dpi_unlock(&f->lock);
}

// ---- core 0: the image and the DMA ----

static uint32_t said_cmd = ~0u;         // the command whose error last_error tells already (SD card, DMA)

static FRESULT sector_io(drive_t *d, int track, int head, int r, bool write) {
    const geom_t *g = d->g;
    uint32_t size = 128u << g->n;
    FSIZE_t off = ((FSIZE_t)(track * g->heads + head) * g->spt + (FSIZE_t)(r - 1)) * size;
    FRESULT fr = f_lseek(&d->fil, off);
    UINT n = 0;
    if (fr == FR_OK) fr = write ? f_write(&d->fil, f->buf, size, &n) : f_read(&d->fil, f->buf, size, &n);
    if (fr == FR_OK && n != size) fr = FR_DISK_ERR;
    if (fr != FR_OK) {
        f->errors++;
        snprintf(f->last_error, sizeof(f->last_error), "%s C%d H%d R%d: FatFs %d", write ? "write" : "read", track,
                 head, r, fr);
        said_cmd = f->commands;
        sd_health_error(write ? "FDC write" : "FDC read", fr);
    }
    return fr;
}

// A gap in the characters of the serial cards first (bm.h: a session must not be inside a pasted line), then the
// bus. The RTS rule of bm_begin_retry is not for this: the Z80 waits for the disk now, it serves no transfer.
static const char *take_bus(void) {
    uint32_t t0 = time_us_32();
    // a monitor that boots from the disk (MON130711 J. Biba) reads it at once after the reset, before SAPI counts as
    // running: wait for it rather than overrun 145 times (2026-10-19)
    while (!dpi_bus_sapi_running() && time_us_32() - t0 < RUNNING_MAX_US) tight_loop_contents();
    for (;;) {
        while (!bm_uart_chars_quiet() && time_us_32() - t0 < UART_CHARS_MAX_US) tight_loop_contents();
        const char *err = bm_begin();
        if (!bm_no_hlda(err) || time_us_32() - t0 > 2000000u) return err;
        bm_hold_refused();
    }
}

// k bytes between buf and the memory of SAPI through 8257 channel 2, as far as its count goes. Returns the bytes
// moved, *tc when the count ended (TC); -1: the channel is off (no DACK: the chip overruns), -2: no bus.
static int dma_move(int k, bool to_mem, bool *tc) {
    dpi_lock(&f->lock);
    bool en = (f->mode & 0x04) != 0;
    uint16_t a = f->addr[2], cnt = f->count[2];
    dpi_unlock(&f->lock);
    *tc = false;
    if (!en) return -1;
    int left = (cnt & 0x3FFF) + 1, cyc = cnt >> 14;
    int n = k < left ? k : left;
    const char *err = take_bus();
    if (err) {
        snprintf(f->last_error, sizeof(f->last_error), "DMA: %s", err);
        said_cmd = f->commands;
        return -2;
    }
    uint32_t t0 = time_us_32();         // the bus is ours from here (the waits of take_bus left out)
    for (int i = 0; i < n; i++) {
        uint16_t m = (uint16_t)(a + i);
        if (to_mem) {
            if (cyc == 1) bm_mem_write(m, f->buf[i]);
        } else {
            f->buf[i] = cyc == 2 ? bm_mem_read(m) : 0xFF;
        }
    }
    bm_end();
    uint32_t us = time_us_32() - t0;
    if (us > f->bus_us_max) f->bus_us_max = us;
    f->dma_bytes += (uint32_t)n;
    dpi_lock(&f->lock);
    f->addr[2] = (uint16_t)(a + n);
    f->count[2] = (uint16_t)((cnt & 0xC000) | ((cnt - n) & 0x3FFF));
    if (n == left) {
        *tc = true;
        f->status |= 0x04;
        if (f->mode & 0x80) {           // autoload: channel 2 starts again with channel 3's values
            f->addr[2] = f->addr[3];
            f->count[2] = f->count[3];
            f->status |= 0x10;
        } else if (f->mode & 0x40) {
            f->mode &= (uint8_t)~0x04;  // TC stop
        }
    }
    dpi_unlock(&f->lock);
    return n;
}

typedef struct {
    int op, unit, head;
    bool mt, mfm, sk, deleted;
    uint8_t c, h, r, n, eot, gpl, dtl, fill;
    uint8_t out[7];
} job_t;

static void finish(job_t *j, uint8_t ic, uint8_t s1, uint8_t s2, uint8_t c, uint8_t h, uint8_t r, uint8_t n) {
    uint8_t o[7] = {(uint8_t)(ic | j->head << 2 | j->unit), s1, s2, c, h, r, n};
    memcpy(j->out, o, 7);
    if (!(ic & 0xC0)) return;
    f->errors++;
    // why, for 'disk' and the web (2026-10-20: three reads of an empty drive showed only "errors 3")
    if (said_cmd != f->commands) {
        snprintf(f->last_error, sizeof(f->last_error), "unit %d C%d H%d R%d: ST0 %02X ST1 %02X ST2 %02X%s", j->unit, c,
                 h, r, o[0], s1, s2, (o[0] & ST0_NR) ? " (not ready: no disk?)"
                                     : (s1 & 0x01) ? " (no address mark: no disk?)" : "");
    }
}

// the next C H R after a sector (the result after TC, as the chip)
static void next_chr(job_t *j, uint8_t *c, uint8_t *h, uint8_t *r) {
    *c = j->c, *h = j->h, *r = (uint8_t)(j->r + 1);
    if (j->r == j->eot) {
        if (j->mt && j->h == 0) *h = 1, *r = 1;
        else *c = (uint8_t)(j->c + 1), *r = 1;
    }
}

static void run(job_t *j) {
    drive_t *d = drive_of(j->unit);
    if (!ready(j->unit)) {
        finish(j, IC_ABNORMAL | ST0_NR, 0, 0, j->c, j->h, j->r, j->n);
        return;
    }
    if (!d || !d->open) {               // FDC-1 (RDY grounded) without a disk: no index, the chip would wait for
        finish(j, IC_ABNORMAL, ST1_MA, 0, j->c, j->h, j->r, j->n);     // ever; "missing address mark" instead
        return;
    }
    const geom_t *g = d->g;
    int kbps = f->mfc ? 250 : (g->kbps == 500 || !g->mfm ? (j->mfm ? 500 : 250) : (j->mfm ? 250 : 125));
    bool ids = j->mfm == g->mfm && kbps == g->kbps && j->head < g->heads;   // the head reads the ID marks
    if ((j->op == OP_WRITE || j->op == OP_FORMAT) && d->wp) {
        finish(j, IC_ABNORMAL, ST1_NW, 0, j->c, j->h, j->r, j->n);
        return;
    }
    if (j->op == OP_FORMAT) {           // the IDs of the sectors by DMA (C H R N each), the track filled
        int want = 4 * j->eot;
        bool tc;
        if (want > (int)sizeof(f->buf)) want = (int)sizeof(f->buf);
        int got = dma_move(want, false, &tc);
        if (got < 0) {
            f->overruns++;
            finish(j, IC_ABNORMAL, ST1_OR, 0, 0, 0, 0, 0);
            return;
        }
        uint8_t last[4] = {0, 0, 0, 0};
        if (got >= 4) memcpy(last, f->buf + got - 4, 4);
        bool fits = j->n == g->n && j->eot == g->spt && j->mfm == g->mfm && j->head < g->heads && d->track < g->tracks;
        if (fits) {
            memset(f->buf, j->fill, sizeof(f->buf));
            for (int r = 1; r <= g->spt; r++) {
                if (sector_io(d, d->track, j->head, r, true) != FR_OK) break;
            }
            f->formats++;
        } else {
            config_log("%s: FORMAT %s N=%d x %d head %d does not fit the image (%s), not kept", f->name,
                       j->mfm ? "MFM" : "FM", j->n, j->eot, j->head, g->name);
        }
        finish(j, IC_NORMAL, 0, 0, last[0], last[1], last[2], last[3]);
        return;
    }
    if (!ids || d->track >= g->tracks) {
        finish(j, IC_ABNORMAL, ST1_MA, 0, j->c, j->h, j->r, j->n);
        return;
    }
    if (j->op == OP_READ_ID) {
        finish(j, IC_NORMAL, 0, 0, d->track, (uint8_t)j->head, 1, g->n);
        return;
    }
    uint8_t st1 = 0, st2 = 0;
    int done = 0;
    for (;;) {
        int r = j->op == OP_READ_TRACK ? done + 1 : j->r;   // READ TRACK: the sectors in their order
        if (j->op == OP_READ_TRACK && r > g->spt) {             // round the track and on: the end
            finish(j, IC_ABNORMAL, ST1_EN | st1, st2, j->c, j->h, j->r, j->n);
            return;
        }
        if (j->op == OP_READ_TRACK && j->r != r) st1 |= ST1_ND;
        bool same = j->c == d->track && j->h == j->head && r >= 1 && r <= g->spt && j->n == g->n;
        if (!same && j->op != OP_READ_TRACK) {
            if (j->c != d->track) st2 |= j->c == 0xFF ? ST2_BC : ST2_WC;
            finish(j, IC_ABNORMAL, ST1_ND | st1, st2, j->c, j->h, j->r, j->n);
            return;
        }
        int size = 128 << g->n;
        int bytes = (j->n == 0 && j->dtl < 128) ? j->dtl : size;
        bool tc = false, skip = false;
        if (j->op == OP_WRITE) {
            memset(f->buf, 0, sizeof(f->buf));          // after TC the rest of the sector is written with zeros
            int got = dma_move(bytes, false, &tc);
            if (got < 0) {
                f->overruns++;
                finish(j, IC_ABNORMAL, ST1_OR | st1, st2, j->c, j->h, j->r, j->n);
                return;
            }
            if (sector_io(d, d->track, j->head, r, true) != FR_OK) {
                finish(j, IC_ABNORMAL, ST1_DE | st1, st2, j->c, j->h, j->r, j->n);
                return;
            }
            f->sectors_written++;
        } else {
            if (j->op == OP_READ && j->deleted) {      // READ DELETED DATA: the images have only normal data
                st2 |= ST2_CM;
                skip = j->sk;
            }
            if (!skip) {
                if (sector_io(d, d->track, j->head, r, false) != FR_OK) {
                    finish(j, IC_ABNORMAL, ST1_DE | st1, 0x20 | st2, j->c, j->h, j->r, j->n);
                    return;
                }
                int got = dma_move(bytes, true, &tc);
                if (got < 0) {
                    f->overruns++;
                    finish(j, IC_ABNORMAL, ST1_OR | st1, st2, j->c, j->h, j->r, j->n);
                    return;
                }
                f->sectors_read++;
            }
        }
        done++;
        uint8_t nc, nh, nr;
        j->r = (uint8_t)r;
        next_chr(j, &nc, &nh, &nr);
        if (tc || (j->op == OP_READ && (st2 & ST2_CM) && !j->sk)) {
            finish(j, IC_NORMAL, st1, st2, nc, nh, nr, j->n);
            return;
        }
        if (j->op == OP_READ_TRACK ? done >= j->eot : r == j->eot) {
            if (j->op == OP_READ_TRACK) {
                finish(j, IC_NORMAL, st1, st2, nc, nh, nr, j->n);
                return;
            }
            if (j->mt && j->h == 0 && g->heads > 1) {  // multi-track: on to head 1
                j->h = 1;
                j->r = 1;
                j->head = 1;
                continue;
            }
            finish(j, IC_ABNORMAL, ST1_EN | st1, st2, nc, nh, nr, j->n);
            return;
        }
        if (j->op != OP_READ_TRACK) j->r = nr;
    }
}

void fdc_poll(void) {
    if (!f || !f->job) return;
    job_t j;
    dpi_lock(&f->lock);
    uint32_t gen = f->gen;
    uint8_t *c = f->cmd;
    int opc = c[0] & 0x1F;
    memset(&j, 0, sizeof(j));
    j.unit = c[1] & 3;
    j.head = (c[1] >> 2) & 1;
    j.mt = (c[0] & 0x80) != 0;
    j.mfm = (c[0] & 0x40) != 0;
    j.sk = (c[0] & 0x20) != 0;
    j.deleted = opc == 0x0C || opc == 0x09;
    j.op = opc == 0x05 || opc == 0x09 ? OP_WRITE : opc == 0x02 ? OP_READ_TRACK : opc == 0x0A ? OP_READ_ID
         : opc == 0x0D ? OP_FORMAT : OP_READ;
    if (j.op == OP_FORMAT) {
        j.n = c[2];
        j.eot = c[3];
        j.gpl = c[4];
        j.fill = c[5];
    } else if (j.op != OP_READ_ID) {
        j.c = c[2];
        j.h = c[3];
        j.r = c[4];
        j.n = c[5];
        j.eot = c[6];
        j.gpl = c[7];
        j.dtl = c[8];
    }
    bool nd = f->nd;
    dpi_unlock(&f->lock);
    static bool told;
    if (nd && !told) {
        told = true;
        config_log("%s: SPECIFY asked for the non-DMA mode, not emulated: the DMA is used", f->name);
    }
    run(&j);
    dpi_lock(&f->lock);
    if (f->gen == gen && f->phase == PH_EXEC) {     // not reset meanwhile
        result(j.out, 7);
        f->job = false;
    }
    dpi_unlock(&f->lock);
}

void fdc_reset(void) {
    if (!f) return;
    dpi_lock(&f->lock);
    f->mode = f->status = 0;            // 8257: all channels off
    f->flip = false;
    f->ctrl = f->motors = 0;            // /RES clears the registers of the board
    f->in_reset = false;
    chip_reset(false);
    dpi_unlock(&f->lock);
}

// ---- the disks ----

static const char *full_path(const char *name, char *buf, size_t size) {
    if (name[0] == '/') snprintf(buf, size, "0:%s", name);
    else snprintf(buf, size, "0:%s/%s", f->folder, name);
    return buf;
}

static void close_drive(drive_t *d) {
    if (d->open) {
        f_close(&d->fil);
        d->open = false;
    }
}

// NULL = done, else why not
static const char *mount(int i, const char *name, bool wp) {
    drive_t *d = &f->drv[i];
    close_drive(d);
    d->path[0] = 0;
    if (!name || !name[0]) return NULL;         // eject
    char p[80];
    full_path(name, p, sizeof(p));
    FRESULT fr = f_open(&d->fil, p, wp ? FA_READ : (FA_READ | FA_WRITE));
    if (fr == FR_DENIED && !wp) {               // a read-only file: protected
        wp = true;
        fr = f_open(&d->fil, p, FA_READ);
    }
    if (fr != FR_OK) return fr == FR_NO_FILE ? "no such file" : "cannot be opened";
    const geom_t *g = NULL;
    for (size_t k = 0; k < sizeof(geoms) / sizeof(geoms[0]); k++) {
        if (f_size(&d->fil) == geoms[k].size) g = &geoms[k];
    }
    if (!g) {
        f_close(&d->fil);
        return "unknown size (8\" SS SD 256256 B, HD, DD, SAPI-1.5 .sp2/.sp1)";
    }
    dpi_lock(&f->lock);
    d->g = g;
    d->wp = wp;
    snprintf(d->path, sizeof(d->path), "%s", p);
    d->open = true;
    dpi_unlock(&f->lock);
    sd_health_track(&d->fil);
    return NULL;
}

static void save_drive(int i) {
    char k[8];
    drive_t *d = &f->drv[i];
    const char *p = d->path[0] ? d->path + 2 : "";      // without "0:"
    size_t fl = strlen(f->folder);
    const char *name = p;
    if (!strncasecmp(p, f->folder, fl) && p[fl] == '/') name = p + fl + 1;
    snprintf(k, sizeof(k), "drive_%c", 'a' + i);
    FRESULT fr = ini_set(CONFIG_PATH, f->section, k, name);
    snprintf(k, sizeof(k), "wp_%c", 'a' + i);
    if (fr == FR_OK) fr = ini_set(CONFIG_PATH, f->section, k, d->wp && p[0] ? "1" : "");
    config_log("%s drive %c: %s%s%s", f->name, 'A' + i, name[0] ? name : "ejected", d->wp && p[0] ? " (wp)" : "",
               fr == FR_OK ? "" : ", DPI.INI not written");
}

static bool init(bool mfc) {
    const char *section = mfc ? "card.mfc" : "card.fdc", *type = mfc ? "MFC-1A" : "FDC-1";
    static char v[80];
    if (!config_get(section, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, type)) {
        config_problem("DPI.INI [%s] type=%s: %s, card off", section, v, type);
        return false;
    }
    if (f) {
        config_problem("%s: the %s is on these ports already (04h-0Fh): one of them, card off", type, f->name);
        return false;
    }
    fdc_t *n = pool_take(type, sizeof(fdc_t));
    if (!n) {
        config_problem("%s: no %u B in the RAM pool ('mem'), card off", type, (unsigned)sizeof(fdc_t));
        return false;
    }
    f = n;
    f->mfc = mfc;
    f->name = type;
    f->section = section;
    snprintf(f->folder, sizeof(f->folder), "/FDC");
    if (config_get(section, "folder", v, sizeof(v)) && v[0]) snprintf(f->folder, sizeof(f->folder), "%s", v);
    chip_reset(false);
    for (int i = 0; i < DRIVES; i++) {
        char k[8], w[8];
        snprintf(k, sizeof(k), "drive_%c", 'a' + i);
        if (!config_get(section, k, v, sizeof(v)) || !v[0]) continue;
        snprintf(k, sizeof(k), "wp_%c", 'a' + i);
        bool wp = config_get(section, k, w, sizeof(w)) && w[0] == '1';
        const char *e = mount(i, v, wp);
        if (e) config_problem("%s drive %c: %s: %s", type, 'A' + i, v, e);
    }
    if (mfc) {
        devio_map(0x04, 0x05, fdc_read, fdc_write, DEVIO_WRITE_WAIT);
        devio_map(0x08, 0x08, fdc_read, fdc_write, DEVIO_WRITE_WAIT);
        devio_map(0x0C, 0x0D, fdc_read, fdc_write, DEVIO_WRITE_WAIT);
        devio_map(0x0F, 0x0F, NULL, fdc_write, DEVIO_WRITE_WAIT);
    } else {
        devio_map(0x04, 0x0E, fdc_read, fdc_write, DEVIO_WRITE_WAIT);
        devio_map(0x0F, 0x0F, NULL, fdc_write, DEVIO_WRITE_WAIT);
    }
    config_log("%s on 04h-0Fh (8272 0Ch-0Dh, 8257 channel 2), disks in %s", type, f->folder);
    return true;
}

bool fdc1_init(void) {
    return init(false);
}

bool mfc1a_init(void) {
    return init(true);
}

void fdc_command(char *args) {
    if (!f) {
        printf("no FDC-1 or MFC-1A (DPI.INI [card.fdc] type=FDC-1, [card.mfc] type=MFC-1A)\n");
        return;
    }
    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (cmd && !strcmp(cmd, "flush")) {
        for (int i = 0; i < DRIVES; i++) if (f->drv[i].open) f_sync(&f->drv[i].fil);
    } else if (cmd) {
        char *dv = strtok_r(NULL, " ", &rest);
        int i = dv ? (dv[0] | 0x20) - 'a' : -1;
        if (i < 0 || i >= DRIVES || dv[1] || (strcmp(cmd, "eject") && strcmp(cmd, "mount")) ||
            (!strcmp(cmd, "mount") && !(rest && *rest))) {
            printf("usage: disk mount fdc <A-D> <image> [wp], disk eject fdc <A-D>\n");
            return;
        }
        bool wp = false;
        const char *name = "";
        if (!strcmp(cmd, "mount")) {
            size_t n = strlen(rest);
            if (n > 3 && !strcmp(rest + n - 3, " wp")) {
                wp = true;
                rest[n - 3] = 0;
            }
            name = rest;
        }
        const char *e = mount(i, name, wp);
        if (e) printf("%c: %s: %s\n", 'A' + i, name, e);
        else save_drive(i);
    }
    fdc_print();
}

void fdc_sd_leaving(void) {
    if (!f) return;
    for (int i = 0; i < DRIVES; i++) {
        if (f->drv[i].open) {
            f_close(&f->drv[i].fil);
            dpi_lock(&f->lock);
            f->drv[i].open = false;     // the path stays: opened again when the card comes back
            dpi_unlock(&f->lock);
        }
    }
}

void fdc_sd_back(void) {
    if (!f) return;
    for (int i = 0; i < DRIVES; i++) {
        drive_t *d = &f->drv[i];
        if (!d->path[0] || d->open) continue;
        char name[80];
        snprintf(name, sizeof(name), "%s", d->path + 2);
        const char *e = mount(i, name, d->wp);
        if (e) printf("\n[fdc] drive %c: %s: %s\n", 'A' + i, name, e);
    }
}

const char *fdc_image(int drive) {
    return f && drive >= 0 && drive < DRIVES && f->drv[drive].open ? f->drv[drive].path : NULL;
}

FIL *fdc_image_file(int drive) {
    return f && drive >= 0 && drive < DRIVES && f->drv[drive].open ? &f->drv[drive].fil : NULL;
}

void fdc_print(void) {
    if (!f) return;
    sh_head(f->name, "04h-0Fh, emulated (8272, DMA 8257 by bus master)");
    sh_line("folder", "%s", f->folder);         // the web inserts disks from there (Disks & tape)
    for (int i = 0; i < DRIVES; i++) {
        drive_t *d = &f->drv[i];
        char label[12];
        snprintf(label, sizeof(label), "drive %c", 'A' + i);
        if (!d->open) {                         // empty ones too: the web offers Insert
            if (d->path[0]) sh_line(label, "%s, the SD card is on the PC", sh_path(d->path));
            else sh_line(label, "empty");
            continue;
        }
        sh_line(label, "%s, %s%s, head on track %d", sh_path(d->path), d->g->name, d->wp ? ", write protected" : "",
                d->track);
    }
    sh_line("sectors", "%lu read, %lu written, %lu tracks formatted; DMA %lu B, the bus held at most %lu us",
            (unsigned long)f->sectors_read, (unsigned long)f->sectors_written, (unsigned long)f->formats,
            (unsigned long)f->dma_bytes, (unsigned long)f->bus_us_max);
    if (f->errors || f->overruns) {
        sh_line("errors", "%s%lu (%lu overruns: DMA off or no bus)%s%s%s", sh_red(), (unsigned long)f->errors,
                (unsigned long)f->overruns, f->last_error[0] ? ", the last: " : "", f->last_error, sh_off());
    }
    if (sh_detail()) {
        dpi_lock(&f->lock);
        uint8_t m = msr(), mode = f->mode, st = f->status, ctrl = f->ctrl;
        uint16_t a = f->addr[2], c = f->count[2];
        int ph = f->phase;
        dpi_unlock(&f->lock);
        sh_line("8272", "MSR %02X, %s, %lu commands, PCN %d %d %d %d", m,
                ph == PH_CMD ? "idle" : ph == PH_EXEC ? "executing" : "result", (unsigned long)f->commands, f->pcn[0],
                f->pcn[1], f->pcn[2], f->pcn[3]);
        sh_line("8257", "mode %02X, status %02X, channel 2 address %04X count %04X", mode, st, a, c);
        char t[64];
        int o = 0, cl = command_length(f->cmd[0]);
        for (int i = 0; i < cl && o < 50; i++) o += snprintf(t + o, sizeof(t) - (size_t)o, "%02X ", f->cmd[i]);
        sh_line("command", "%s(%d of %d bytes in), result %d of %d read", t, f->cmd_n ? f->cmd_n : cl, cl, f->res_pos,
                f->res_n);
        sh_line(f->mfc ? "0Fh" : "0Eh 0Fh", f->mfc ? "%02X" : "%02X %02X", ctrl, f->motors);
    }
}
