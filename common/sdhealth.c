// SD card health, see sdhealth.h

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "diskio.h"
#include "hw_config.h"
#include "sd_card.h"
#include "repo_fs.h"
#include "sdhealth.h"

#define TRACKED 8
#define MSGS 4
#define RETRY_MS 500
#define RETRY_MAX_MS 8000

typedef struct {
    uint32_t ms;                                // time since the start of the DPI
    char where[16];
    uint8_t fr;
} sd_err_t;

static bool armed;
static bool trouble;
static uint32_t errors, attempts, recoveries;
static sd_err_t first, last;
static FIL *tracked[TRACKED];
static uint8_t n_tracked;
static uint32_t next_try_ms, backoff_ms = RETRY_MS;
static uint32_t last_restart_ms, last_restart_us;
static struct { uint32_t ms; char text[80]; } msgs[MSGS];
static uint8_t msg_head, msg_n;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

// The driver's error messages (EMSG_PRINTF) land here instead of nowhere (no USE_PRINTF in no-OS-FatFS)
void put_out_error_message(const char *s) {
    uint8_t i = (uint8_t)((msg_head + msg_n) % MSGS);
    if (msg_n == MSGS) msg_head = (uint8_t)((msg_head + 1) % MSGS); else msg_n++;
    msgs[i].ms = now_ms();
    strncpy(msgs[i].text, s, sizeof(msgs[i].text) - 1);
    msgs[i].text[sizeof(msgs[i].text) - 1] = 0;
    size_t n = strlen(msgs[i].text);
    if (n && msgs[i].text[n - 1] == '\n') msgs[i].text[n - 1] = 0;
    if (armed) trouble = true;
}

void sd_health_init(void) {
    armed = true;
}

void sd_health_error(const char *where, FRESULT fr) {
    if (!armed) return;
    // FR_DISK_ERR, FR_NOT_READY and FR_INT_ERR (also the error FatFs keeps in a FIL) mean the card, not a name or a
    // full disk
    if (fr != FR_DISK_ERR && fr != FR_NOT_READY && fr != FR_INT_ERR) return;
    sd_err_t e = {now_ms(), "", (uint8_t)fr};
    strncpy(e.where, where, sizeof(e.where) - 1);
    if (!errors) first = e;
    last = e;
    errors++;
    trouble = true;
}

void sd_health_track(FIL *f) {
    for (uint8_t i = 0; i < n_tracked; i++) if (tracked[i] == f) return;
    if (n_tracked < TRACKED) tracked[n_tracked++] = f;
}

// First the card is asked for its status (CMD13). If it answers, it is not initialised again: only the errors kept
// in the open FILs go (a card that answers was set back by an init and failed the next write, 2026-10-16).
// Otherwise it can be in the middle of anything: a multi-block write waits for the stop token FDh, a busy card holds
// DO low. Then the usual init (CMD0 ...). A card that does not drive DO at all (it answered FFh to CMD0, CMD12 and a
// data block with a wrong CRC, 2026-10-16) comes back only without power: `sd probe` shows that state.
bool sd_health_restart(void) {
    sd_card_t *sd = sd_get_by_num(0);
    if (!sd) return false;
    uint32_t t0 = time_us_32();
    if (!(sd->state.m_Status & STA_NOINIT) && sd->sd_test_com(sd)) {
        last_restart_ms = now_ms();
        last_restart_us = time_us_32() - t0;
        for (uint8_t i = 0; i < n_tracked; i++) {
            if (tracked[i]->obj.fs) tracked[i]->err = 0;
        }
        return true;
    }
    spi_inst_t *spi = sd->spi_if_p->spi->hw_inst;
    static uint8_t ff[64];
    memset(ff, 0xFF, sizeof(ff));
    sd_lock(sd);
    uint8_t token = 0xFD;
    spi_write_blocking(spi, &token, 1);
    for (int i = 0; i < 12; i++) spi_write_blocking(spi, ff, sizeof(ff));
    uint8_t r = 0;
    absolute_time_t until = make_timeout_time_ms(500);
    while (!time_reached(until)) {
        spi_read_blocking(spi, 0xFF, &r, 1);
        if (r == 0xFF) break;
    }
    sd_unlock(sd);
    sd->deinit(sd);
    DSTATUS st = sd->init(sd);
    bool ok = !(st & STA_NOINIT);
    if (ok) {
        static uint8_t buf[512];
        ok = sd->read_blocks(sd, buf, 0, 1) == SD_BLOCK_DEVICE_ERROR_NONE;
    }
    last_restart_ms = now_ms();
    last_restart_us = time_us_32() - t0;
    if (ok) {
        for (uint8_t i = 0; i < n_tracked; i++) {
            if (tracked[i]->obj.fs) tracked[i]->err = 0;    // FatFs would refuse the FIL for good otherwise
        }
    }
    return ok;
}

bool sd_health_recover_now(void) {
    if (!trouble || repo_sdcard_lent()) return false;
    uint32_t now = now_ms();
    if ((int32_t)(now - next_try_ms) < 0) return false;
    attempts++;
    if (sd_health_restart()) {
        recoveries++;
        trouble = false;
        backoff_ms = RETRY_MS;
        printf("[sd] the card answers again (recovery %lu, %lu us)\n", (unsigned long)recoveries,
               (unsigned long)last_restart_us);
        next_try_ms = now + RETRY_MS;
        return true;
    } else {
        backoff_ms = backoff_ms * 2 > RETRY_MAX_MS ? RETRY_MAX_MS : backoff_ms * 2;
        printf("[sd] the card does not answer (attempt %lu), next in %lu ms\n", (unsigned long)attempts,
               (unsigned long)backoff_ms);
    }
    next_try_ms = now + backoff_ms;
    return false;
}

void sd_health_service(void) {
    sd_health_recover_now();
}

static spi_t *card_spi(void) {
    sd_card_t *sd = sd_get_by_num(0);
    return sd && sd->spi_if_p ? sd->spi_if_p->spi : NULL;
}

void sd_health_spi_mhz(float mhz) {
    spi_t *s = card_spi();
    if (!s || mhz < 0.4f || mhz > 25.0f) return;
    s->baud_rate = (uint)(mhz * 1000000.0f);
    spi_set_baudrate(s->hw_inst, s->baud_rate);
}

static void print_err(const char *what, const sd_err_t *e) {
    printf("  %s: %lu.%03lu s after the start, %s, FatFs %u\n", what, (unsigned long)(e->ms / 1000),
           (unsigned long)(e->ms % 1000), e->where, e->fr);
}

uint32_t sd_health_errors(void) {
    return errors;
}

bool sd_health_trouble(void) {
    return trouble;
}

void sd_health_print(void) {
    spi_t *s = card_spi();
    sd_card_t *sd = sd_get_by_num(0);
    printf("SD card: SPI %lu Hz (set %lu Hz), status %02X, %lu errors, %lu recovery attempts, %lu recovered%s\n",
           (unsigned long)(s ? spi_get_baudrate(s->hw_inst) : 0), (unsigned long)(s ? s->baud_rate : 0),
           sd ? sd->state.m_Status : 0xFF, (unsigned long)errors, (unsigned long)attempts, (unsigned long)recoveries,
           trouble ? ", IN TROUBLE" : "");
    if (errors) {
        print_err("first error", &first);
        print_err("last error", &last);
    }
    if (last_restart_ms) {
        printf("  last restart %lu.%03lu s after the start, took %lu us\n", (unsigned long)(last_restart_ms / 1000),
               (unsigned long)(last_restart_ms % 1000), (unsigned long)last_restart_us);
    }
    for (uint8_t i = 0; i < msg_n; i++) {
        uint8_t k = (uint8_t)((msg_head + i) % MSGS);
        printf("  driver %lu.%03lu s: %s\n", (unsigned long)(msgs[k].ms / 1000), (unsigned long)(msgs[k].ms % 1000),
               msgs[k].text);
    }
    printf("  %u files kept open and repaired after a recovery\n", n_tracked);
}

// Console: what a stuck card answers. At 400 kHz: idle clocks, then CMD0 (GO_IDLE) and CMD12 (STOP_TRANSMISSION)
// three times each, 16 answer bytes after every command, then how many of 1024 more bytes are not FFh.
static void probe_cmd(spi_inst_t *spi, const uint8_t cmd[6], const char *name) {
    uint8_t ans[16];
    spi_write_blocking(spi, cmd, 6);
    spi_read_blocking(spi, 0xFF, ans, sizeof(ans));
    printf("  %-5s ->", name);
    for (int i = 0; i < 16; i++) printf(" %02X", ans[i]);
    printf("\n");
}

void sd_health_probe(void) {
    sd_card_t *sd = sd_get_by_num(0);
    spi_t *s = card_spi();
    if (!sd || !s) return;
    static const uint8_t cmd0[6] = {0x40, 0, 0, 0, 0, 0x95}, cmd12[6] = {0x4C, 0, 0, 0, 0, 0x61};
    static uint8_t ff[128], buf[256];
    memset(ff, 0xFF, sizeof(ff));
    sd_lock(sd);
    uint baud = spi_get_baudrate(s->hw_inst);
    spi_set_baudrate(s->hw_inst, 400000);
    spi_write_blocking(s->hw_inst, ff, 10);
    for (int k = 0; k < 3; k++) {
        probe_cmd(s->hw_inst, cmd0, "CMD0");
        probe_cmd(s->hw_inst, cmd12, "CMD12");
    }
    unsigned not_ff = 0, zero = 0;
    for (int k = 0; k < 4; k++) {
        spi_read_blocking(s->hw_inst, 0xFF, buf, sizeof(buf));
        for (unsigned i = 0; i < sizeof(buf); i++) {
            not_ff += buf[i] != 0xFF;
            zero += buf[i] == 0;
        }
    }
    printf("  then 1024 bytes: %u not FFh, %u of them 00h (00h = DO held low, busy)\n", not_ff, zero);
    // A card that waits for the data of a write ignores commands. Give it a block with a wrong CRC (the CRC of 512
    // zeros is 0000h, FFFFh is sent): with CRC on (CMD59, the driver's default) it refuses the block, writes
    // nothing and answers the data response xxx01011b.
    uint8_t tok = 0xFE, crc[2] = {0xFF, 0xFF}, resp[8];
    memset(buf, 0, sizeof(buf));
    spi_write_blocking(s->hw_inst, &tok, 1);
    spi_write_blocking(s->hw_inst, buf, 256);
    spi_write_blocking(s->hw_inst, buf, 256);
    spi_write_blocking(s->hw_inst, crc, 2);
    spi_read_blocking(s->hw_inst, 0xFF, resp, sizeof(resp));
    printf("  data block, wrong CRC ->");
    for (int i = 0; i < 8; i++) printf(" %02X", resp[i]);
    printf("\n");
    for (int k = 0; k < 2; k++) {
        spi_read_blocking(s->hw_inst, 0xFF, buf, sizeof(buf));
        probe_cmd(s->hw_inst, cmd0, "CMD0");
    }
    spi_set_baudrate(s->hw_inst, baud);
    sd_unlock(sd);
}

// Console stress test: /SDSTRESS.BIN of 4 MB, then for 'seconds' random 4 KB writes and reads as the RAM disk does,
// every block checked against its pattern (block number and a write count per block). The main loop stands
// meanwhile (SAPI should be idle); Wi-Fi goes on in the background.
#define STRESS_PATH   "0:/SDSTRESS.BIN"
#define STRESS_BLOCKS 1024
#define STRESS_BLK    4096

static void stress_fill(uint8_t *b, uint32_t blk, uint8_t gen) {
    uint32_t x = blk * 2654435761u ^ (uint32_t)gen * 40503u ^ 0x5A5A5A5Au;
    for (int i = 0; i < STRESS_BLK; i += 4) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        memcpy(b + i, &x, 4);
    }
}

void sd_health_stress(unsigned seconds) {
    static FIL f;
    static uint8_t buf[STRESS_BLK], chk[STRESS_BLK], gen[STRESS_BLOCKS];
    UINT n;
    uint32_t t0 = now_ms();
    FRESULT fr = f_open(&f, STRESS_PATH, FA_READ | FA_WRITE | FA_OPEN_ALWAYS);
    if (fr != FR_OK) {
        printf("stress: open %d\n", fr);
        return;
    }
    {                                   // every run: the blocks of an earlier run hold later writes
        printf("stress: writing 4 MB ...\n");
        for (uint32_t b = 0; b < STRESS_BLOCKS && fr == FR_OK; b++) {
            stress_fill(buf, b, 0);
            fr = f_write(&f, buf, STRESS_BLK, &n);
        }
        if (fr == FR_OK) fr = f_sync(&f);
        printf("stress: 4 MB in %lu ms, FatFs %d\n", (unsigned long)(now_ms() - t0), fr);
    }
    memset(gen, 0, sizeof(gen));
    uint32_t ops = 0, writes = 0, bad = 0, fails = 0, max_us = 0, rnd = time_us_32(), next_print = now_ms() + 5000;
    uint32_t err0 = errors;
    uint32_t end = now_ms() + seconds * 1000u;
    while ((int32_t)(now_ms() - end) < 0) {
        rnd ^= rnd << 13;
        rnd ^= rnd >> 17;
        rnd ^= rnd << 5;
        uint32_t b = rnd % STRESS_BLOCKS;
        bool wr = (rnd >> 16) & 1;
        uint32_t t = time_us_32();
        fr = f_lseek(&f, (FSIZE_t)b * STRESS_BLK);
        if (wr) {
            gen[b]++;
            stress_fill(buf, b, gen[b]);
            if (fr == FR_OK) fr = f_write(&f, buf, STRESS_BLK, &n);
            if (fr == FR_OK && (ops & 15) == 15) fr = f_sync(&f);
            writes++;
        } else {
            if (fr == FR_OK) fr = f_read(&f, chk, STRESS_BLK, &n);
            stress_fill(buf, b, gen[b]);
            if (fr == FR_OK && memcmp(buf, chk, STRESS_BLK)) {
                bad++;
                if (bad <= 8) {             // what is there instead: where, how much, an older write, another block
                    int first = -1, diff = 0;
                    for (int i = 0; i < STRESS_BLK; i++) {
                        if (buf[i] != chk[i]) {
                            if (first < 0) first = i;
                            diff++;
                        }
                    }
                    int older = -1;
                    for (int g = 1; g <= 4 && older < 0 && g <= gen[b]; g++) {
                        stress_fill(buf, b, (uint8_t)(gen[b] - g));
                        if (!memcmp(buf, chk, STRESS_BLK)) older = g;
                    }
                    printf("stress: block %lu (write %u) wrong from byte %d, %d bytes differ%s", (unsigned long)b,
                           gen[b], first, diff, older > 0 ? "" : "\n");
                    if (older > 0) printf(", it holds the write %d before\n", older);
                    printf("  read %02X %02X %02X %02X %02X %02X %02X %02X at the first difference\n",
                           chk[first], chk[first + 1], chk[first + 2], chk[first + 3], chk[first + 4],
                           chk[first + 5], chk[first + 6], chk[first + 7]);
                }
            }
        }
        t = time_us_32() - t;
        if (t > max_us) max_us = t;
        ops++;
        if (fr != FR_OK) {
            fails++;
            sd_health_error(wr ? "stress write" : "stress read", fr);
            printf("stress: %s of block %lu failed, FatFs %d after %lu operations\n", wr ? "write" : "read",
                   (unsigned long)b, fr, (unsigned long)ops);
            f.err = 0;
            if (fails > 3) break;
        }
        if ((int32_t)(now_ms() - next_print) >= 0) {
            next_print += 5000;
            printf("stress: %lu operations (%lu writes), %lu wrong blocks, %lu failures, longest %lu us\n",
                   (unsigned long)ops, (unsigned long)writes, (unsigned long)bad, (unsigned long)fails,
                   (unsigned long)max_us);
        }
    }
    f_close(&f);
    printf("stress done: %lu operations (%lu writes, %lu MB), %lu wrong blocks, %lu failures, longest %lu us, "
           "SD errors %lu\n", (unsigned long)ops, (unsigned long)writes, (unsigned long)(ops * STRESS_BLK >> 20),
           (unsigned long)bad, (unsigned long)fails, (unsigned long)max_us, (unsigned long)(errors - err0));
}

void sd_health_test(void) {
    for (uint8_t i = 0; i < n_tracked; i++) {
        if (tracked[i]->obj.fs) tracked[i]->err = FR_DISK_ERR;
    }
    // no error reported here: the next module that uses its FIL meets the error, reports it and recovers at once,
    // as with a real failure
}
