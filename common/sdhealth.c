// SD card health, see sdhealth.h

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/spi.h"
#include "diskio.h"
#include "hw_config.h"
#include "sd_card.h"
#include "repo_fs.h"
#include "sdhealth.h"
#include "shell.h"
#include "pool.h"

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

// What the card got written (2026-10-20, Martin: the RAM disk writes the same blocks over and over, does it wear
// the card out?): FatFs (disk_write, wrapped by the linker) and the PC through USB, in sectors of 512 B. The sum
// over the life of the card is kept on the card itself (/DPI/SDWEAR.TXT), so it goes with the card; written every
// WEAR_SAVE_MS when it grew and before the card goes away (restart, lent to the PC). A power cut loses at most that.
#define WEAR_PATH "0:/DPI/SDWEAR.TXT"
#define WEAR_SAVE_MS (10 * 60 * 1000)
static uint64_t wear_base;                      // sectors in the file at the start
static volatile uint32_t wear_now;              // sectors written since the start
static uint32_t wear_saved, wear_save_ms;       // wear_now at the last save, and when it was tried
static char wear_since[12];                     // the date the counting began
static bool wear_loaded;

DRESULT __real_disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count);
DRESULT __wrap_disk_write(BYTE pdrv, const BYTE *buff, LBA_t sector, UINT count) {
    DRESULT r = __real_disk_write(pdrv, buff, sector, count);
    if (r == RES_OK) wear_now += count;
    return r;
}

void sd_health_written(uint32_t sectors) {
    wear_now += sectors;
}

static void wear_load(void) {
    FIL f;
    char line[48];
    if (f_open(&f, WEAR_PATH, FA_READ) == FR_OK) {
        while (f_gets(line, sizeof(line), &f)) {
            if (!strncmp(line, "sectors ", 8)) wear_base = strtoull(line + 8, NULL, 10);
            else if (!strncmp(line, "since ", 6)) sscanf(line + 6, "%11s", wear_since);
        }
        f_close(&f);
    }
    if (!wear_since[0]) {                       // no file yet: the counting begins today
        DWORD t = get_fattime();
        snprintf(wear_since, sizeof(wear_since), "%04lu-%02lu-%02lu", (unsigned long)((t >> 25) + 1980),
                 (unsigned long)(t >> 21 & 15), (unsigned long)(t >> 16 & 31));
    }
    wear_loaded = true;
    wear_saved = wear_now;
    wear_save_ms = now_ms();
}

void sd_health_wear_save(void) {
    uint32_t n = wear_now;
    if (!wear_loaded || n == wear_saved) return;
    wear_save_ms = now_ms();
    FIL f;
    if (f_open(&f, WEAR_PATH, FA_OPEN_ALWAYS | FA_WRITE) != FR_OK) return;  // FR_NOT_ENABLED: the PC has the card
    char b[160];
    int k = snprintf(b, sizeof(b), "sectors %llu\r\nsince %s\r\n; sectors of 512 B the DPI wrote to this card "
                     "(FatFs and USB), docs/funkce/sd.md\r\n", (unsigned long long)(wear_base + n), wear_since);
    UINT bw;
    bool ok = f_write(&f, b, (UINT)k, &bw) == FR_OK && bw == (UINT)k && f_truncate(&f) == FR_OK;
    if (f_close(&f) == FR_OK && ok) wear_saved = wear_now;  // with its own sectors: they alone do not save again
}

static void fmt_size(char *b, size_t n, uint64_t sectors) {
    uint64_t kb = sectors / 2;
    if (kb >= 10u * 1024 * 1024) {
        snprintf(b, n, "%lu.%lu GB", (unsigned long)(kb >> 20), (unsigned long)((kb & 0xFFFFF) * 10 >> 20));
    } else if (kb >= 10u * 1024) {
        snprintf(b, n, "%lu.%lu MB", (unsigned long)(kb >> 10), (unsigned long)((kb & 0x3FF) * 10 >> 10));
    } else {
        snprintf(b, n, "%lu KB", (unsigned long)kb);
    }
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
    wear_load();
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
    if (!trouble && now_ms() - wear_save_ms >= WEAR_SAVE_MS) sd_health_wear_save();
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
    sh_line(what, "%lu.%03lu s after the start, %s, FatFs %u", (unsigned long)(e->ms / 1000),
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
    if (trouble) sh_line("state", "%sNOT ANSWERING%s (see below; 'sd reinit' after 'expert')", sh_red(), sh_off());
    if (errors) {
        sh_line("errors", "%s%lu%s, %lu recovery attempts, %lu recovered", sh_red(), (unsigned long)errors, sh_off(),
                (unsigned long)attempts, (unsigned long)recoveries);
        print_err("first", &first);
        print_err("last", &last);
    } else {
        sh_line("errors", "none");
    }
    if (wear_loaded) {
        char a[16], b[16];
        fmt_size(a, sizeof(a), wear_now);
        fmt_size(b, sizeof(b), wear_base + wear_now);
        sh_line("written", "%s since the start, %s to this card since %s", a, b, wear_since);
    }
    if (last_restart_ms) {
        sh_line("restart", "%lu.%03lu s after the start, took %lu us", (unsigned long)(last_restart_ms / 1000),
                (unsigned long)(last_restart_ms % 1000), (unsigned long)last_restart_us);
    }
    for (uint8_t i = 0; i < msg_n; i++) {
        uint8_t k = (uint8_t)((msg_head + i) % MSGS);
        sh_line(i ? "" : "driver", "%lu.%03lu s: %s", (unsigned long)(msgs[k].ms / 1000),
                (unsigned long)(msgs[k].ms % 1000), msgs[k].text);
    }
    if (sh_detail()) {
        sh_line("SPI", "%lu Hz (set %lu Hz), status %02X", (unsigned long)(s ? spi_get_baudrate(s->hw_inst) : 0),
                (unsigned long)(s ? s->baud_rate : 0), sd ? sd->state.m_Status : 0xFF);
        sh_line("files", "%u kept open and repaired after a recovery", n_tracked);
    }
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
    // 9 KB borrowed from the RAM pool for the test (pool.h): the RAM disk cache has them the rest of the time
    uint8_t *buf = pool_lend("sd stress", 2u * STRESS_BLK + STRESS_BLOCKS);
    if (!buf) {
        printf("stress: no RAM now ('mem')\n");
        return;
    }
    uint8_t *chk = buf + STRESS_BLK, *gen = chk + STRESS_BLK;
    UINT n;
    uint32_t t0 = now_ms();
    FRESULT fr = f_open(&f, STRESS_PATH, FA_READ | FA_WRITE | FA_OPEN_ALWAYS);
    if (fr != FR_OK) {
        printf("stress: open %d\n", fr);
        pool_return(buf);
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
    memset(gen, 0, STRESS_BLOCKS);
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
    pool_return(buf);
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

// ---- the volume for the console ----

static void put_utf8(char *b, size_t n, size_t *k, uint16_t u) {
    char t[3];
    size_t m;
    if (u < 0x80) {
        t[0] = (char)u;
        m = 1;
    } else if (u < 0x800) {
        t[0] = (char)(0xC0 | u >> 6);
        t[1] = (char)(0x80 | (u & 0x3F));
        m = 2;
    } else {
        t[0] = (char)(0xE0 | u >> 12);
        t[1] = (char)(0x80 | ((u >> 6) & 0x3F));
        t[2] = (char)(0x80 | (u & 0x3F));
        m = 3;
    }
    if (*k + m < n) {
        memcpy(b + *k, t, m);
        *k += m;
    }
}

// FF_USE_LABEL is 0 in the library, so the label entry is read from the first sectors of the root directory
static void read_label(FATFS *fs, char *b, size_t n) {
    static uint8_t sec[512];
    b[0] = 0;
    LBA_t lba = fs->fs_type >= FS_FAT32 ? fs->database + (LBA_t)(fs->dirbase - 2) * fs->csize : fs->dirbase;
    for (int k = 0; k < 4; k++) {
        if (disk_read(fs->pdrv, sec, lba + k, 1) != RES_OK) return;
        for (int e = 0; e < 512; e += 32) {
            const uint8_t *d = sec + e;
            if (d[0] == 0) return;                                  // the end of the directory
            size_t m = 0;
            if (fs->fs_type == FS_EXFAT) {
                if (d[0] != 0x83) continue;                         // volume label: UTF-16, up to 11 characters
                for (int i = 0; i < d[1] && i < 11; i++) put_utf8(b, n, &m, (uint16_t)(d[2 + 2 * i] | d[3 + 2 * i] << 8));
            } else {
                if (d[0] == 0xE5 || d[11] != 0x08) continue;       // AM_VOL alone (long names are 0Fh)
                for (int i = 0; i < 11 && m + 1 < n; i++) b[m++] = d[i] >= 0x20 && d[i] < 0x7F ? (char)d[i] : '?';
                while (m && b[m - 1] == ' ') m--;
            }
            b[m] = 0;
            return;
        }
    }
}

bool sd_volume(sd_volume_t *v, bool count_free) {
    static const char *const types[] = {"?", "FAT12", "FAT16", "FAT32", "exFAT"};
    sd_card_t *sd = sd_get_by_num(0);
    FATFS *fs = sd ? &sd->state.fatfs : NULL;
    if (!fs || !fs->fs_type || trouble) return false;
    v->type = types[fs->fs_type <= FS_EXFAT ? fs->fs_type : 0];
    uint64_t cluster = (uint64_t)fs->csize * 512u;
    v->size = (uint64_t)(fs->n_fatent - 2) * cluster;
    v->free = UINT64_MAX;
    DWORD fre = fs->free_clst;
    FATFS *f2;
    // exFAT and FAT12/16 count fast (a bitmap, a small FAT); FAT32 without FSINFO reads the whole FAT
    if (fre > fs->n_fatent - 2 && (count_free || fs->fs_type != FS_FAT32) && f_getfree("0:", &fre, &f2) != FR_OK) {
        fre = 0xFFFFFFFF;
    }
    if (fre <= fs->n_fatent - 2) v->free = (uint64_t)fre * cluster;
    static char label[sizeof(v->label)];        // read once per mount (the web asks every few seconds)
    static WORD label_id;
    static bool label_ok;
    if (!label_ok || label_id != fs->id) {
        read_label(fs, label, sizeof(label));
        label_id = fs->id;
        label_ok = true;
    }
    memcpy(v->label, label, sizeof(label));
    return true;
}
