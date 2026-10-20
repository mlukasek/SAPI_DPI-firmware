// IDE disk, see ide_disk.h. The register logic follows SAPIemu src/chips/ide_disk.cpp; sector I/O became jobs
// for core 0 (BSY meanwhile).

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "config.h"
#include "board.h"
#include "ide_disk.h"
#include "sdhealth.h"
#include "shell.h"

enum { ST_ERR = 0x01, ST_DRQ = 0x08, ST_DSC = 0x10, ST_DRDY = 0x40, ST_BSY = 0x80 };
enum { ER_ABRT = 0x04, ER_IDNF = 0x10, ER_UNC = 0x40 };
enum { XFER_NONE, XFER_READ, XFER_WRITE };
enum { JOB_NONE, JOB_LOAD, JOB_STORE };

#define HEADS 16
#define SPT 63

void ide_disk_init(ide_disk_t *d, dpi_lock_t *l) {
    d->lock = l;
}

// ---- registers (core 1, lock held) ----

void __not_in_flash_func(ide_disk_reset)(ide_disk_t *d) {
    d->error = 0x01;                       // diagnostic code: no error
    d->count = 1;
    d->lba0 = 1;
    d->lba1 = d->lba2 = 0;
    d->head = 0;
    d->status = ST_DRDY | ST_DSC;
    d->xfer = XFER_NONE;
    d->buf_pos = 0;
    d->remaining = 0;
    d->job = JOB_NONE;
}

static bool __not_in_flash_func(current_lba)(ide_disk_t *d, uint32_t *lba) {
    if (d->head & 0x40) {
        *lba = ((uint32_t)(d->head & 0x0F) << 24) | ((uint32_t)d->lba2 << 16) | ((uint32_t)d->lba1 << 8) | d->lba0;
    } else {                            // CHS: lba0 = sector (1-based), lba1/lba2 = cylinder
        uint32_t cyl = ((uint32_t)d->lba2 << 8) | d->lba1;
        if (d->lba0 == 0) return false;
        *lba = (cyl * HEADS + (d->head & 0x0F)) * SPT + (uint32_t)(d->lba0 - 1);
    }
    return *lba < d->sectors;
}

static void __not_in_flash_func(advance_address)(ide_disk_t *d) {
    uint32_t lba;
    if (!current_lba(d, &lba)) return;
    lba++;
    if (d->head & 0x40) {
        d->lba0 = (uint8_t)lba;
        d->lba1 = (uint8_t)(lba >> 8);
        d->lba2 = (uint8_t)(lba >> 16);
        d->head = (uint8_t)((d->head & 0xF0) | ((lba >> 24) & 0x0F));
    } else {
        uint32_t s = lba % SPT, t = lba / SPT, cyl = t / HEADS;
        d->lba0 = (uint8_t)(s + 1);
        d->head = (uint8_t)((d->head & 0xF0) | (t % HEADS));
        d->lba1 = (uint8_t)cyl;
        d->lba2 = (uint8_t)(cyl >> 8);
    }
}

static void __not_in_flash_func(abort_cmd)(ide_disk_t *d, uint8_t err) {
    d->error = err;
    d->status = ST_DRDY | ST_DSC | ST_ERR;
    d->xfer = XFER_NONE;
}

// a sector for core 0: BSY until it is done
static void __not_in_flash_func(start_job)(ide_disk_t *d, int kind, uint32_t lba) {
    d->job_lba = lba;
    d->job_us = time_us_32();
    d->status = ST_BSY | ST_DRDY | ST_DSC;
    d->job = kind;
}

static void put_string(ide_disk_t *d, int word, int words, const char *s) {
    size_t n = strlen(s);
    for (int i = 0; i < words * 2; i++) d->buffer[word * 2 + (i ^ 1)] = (uint8_t)(i < (int)n ? s[i] : ' ');
}

static void put_word(ide_disk_t *d, int word, uint16_t v) {
    d->buffer[word * 2] = (uint8_t)v;
    d->buffer[word * 2 + 1] = (uint8_t)(v >> 8);
}

static void identify(ide_disk_t *d) {
    memset(d->buffer, 0, sizeof(d->buffer));
    put_word(d, 0, 0x0040);                // fixed disk
    put_word(d, 1, (uint16_t)d->cyls);
    put_word(d, 3, HEADS);
    put_word(d, 6, SPT);
    put_string(d, 10, 10, "DPI1L0001");
    put_string(d, 23, 4, "1.0");
    put_string(d, 27, 20, DPI_BOARD_NAME " IDE disk");
    put_word(d, 47, 0x8001);
    put_word(d, 49, 0x0200);               // LBA supported
    put_word(d, 53, 0x0001);
    put_word(d, 54, (uint16_t)d->cyls);
    put_word(d, 55, HEADS);
    put_word(d, 56, SPT);
    uint32_t chs = (uint32_t)d->cyls * HEADS * SPT;
    put_word(d, 57, (uint16_t)chs);
    put_word(d, 58, (uint16_t)(chs >> 16));
    put_word(d, 60, (uint16_t)d->sectors);
    put_word(d, 61, (uint16_t)(d->sectors >> 16));
}

static void command(ide_disk_t *d, uint8_t cmd) {
    uint32_t lba;
    d->error = 0;
    d->xfer = XFER_NONE;
    switch (cmd) {
    case 0xEC:                          // IDENTIFY DEVICE (built at once: no SD card work)
        identify(d);
        d->buf_pos = 0;
        d->remaining = 1;
        d->xfer = XFER_READ;
        d->status = ST_DRDY | ST_DSC | ST_DRQ;
        break;
    case 0x20: case 0x21:               // READ SECTORS
        d->remaining = d->count ? d->count : 256;
        if (!current_lba(d, &lba)) { abort_cmd(d, ER_IDNF); break; }
        d->buf_pos = 0;
        d->xfer = XFER_READ;
        start_job(d, JOB_LOAD, lba);
        break;
    case 0x30: case 0x31:               // WRITE SECTORS
        d->remaining = d->count ? d->count : 256;
        if (!current_lba(d, &lba)) { abort_cmd(d, ER_IDNF); break; }
        d->buf_pos = 0;
        d->xfer = XFER_WRITE;
        d->status = ST_DRDY | ST_DSC | ST_DRQ;
        break;
    case 0x10: case 0x11: case 0x12: case 0x13:   // RECALIBRATE
    case 0x91:                                    // INITIALIZE DEVICE PARAMETERS
    case 0xE0: case 0xE1: case 0xE2: case 0xE3:   // standby / idle
    case 0xE5:                                    // CHECK POWER MODE
    case 0xE7:                                    // FLUSH CACHE (sectors go to the card at once)
    case 0xEF:                                    // SET FEATURES
    case 0xC6:                                    // SET MULTIPLE MODE
    case 0x40: case 0x41:                         // READ VERIFY
    case 0x70:                                    // SEEK
        if (cmd == 0xE5) d->count = 0xFF;            // active / idle
        d->status = ST_DRDY | ST_DSC;
        break;
    case 0x90:                                    // EXECUTE DEVICE DIAGNOSTIC
        d->error = 0x01;
        d->status = ST_DRDY | ST_DSC;
        break;
    default:
        abort_cmd(d, ER_ABRT);
        break;
    }
}

uint16_t __not_in_flash_func(ide_disk_read_reg)(ide_disk_t *d, bool cs1, int reg) {
    if (!d->present) return 0xFFFF;        // no drive: floating bus
    reg &= 7;
    if (!cs1) return reg == 6 ? d->status : 0xFF;   // alternate status; drive address not used
    if ((d->head & 0x10) && reg != 6) return 0x00;  // slave selected, not present
    switch (reg) {
    case 0: {
        if (d->xfer != XFER_READ || (d->status & ST_BSY)) return 0xFFFF;
        uint16_t w = (uint16_t)(d->buffer[d->buf_pos] | (d->buffer[d->buf_pos + 1] << 8));
        d->buf_pos += 2;
        if (d->buf_pos >= 512) {
            uint32_t lba;
            d->buf_pos = 0;
            d->remaining--;
            advance_address(d);
            if (d->remaining > 0 && current_lba(d, &lba)) {
                start_job(d, JOB_LOAD, lba);
            } else {
                d->xfer = XFER_NONE;
                d->status = ST_DRDY | ST_DSC;
            }
        }
        return w;
    }
    case 1: return d->error;
    case 2: return d->count;
    case 3: return d->lba0;
    case 4: return d->lba1;
    case 5: return d->lba2;
    case 6: return d->head;
    default: return d->status;
    }
}

void __not_in_flash_func(ide_disk_write_reg)(ide_disk_t *d, bool cs1, int reg, uint16_t value) {
    if (!d->present) return;
    reg &= 7;
    uint8_t v = (uint8_t)value;
    if (!cs1) {
        if (reg == 6) {
            if ((v & 0x04) && !(d->devctl & 0x04)) ide_disk_reset(d);     // SRST
            d->devctl = v;
        }
        return;
    }
    switch (reg) {
    case 0:
        if (d->xfer != XFER_WRITE || (d->status & ST_BSY)) return;
        d->buffer[d->buf_pos] = (uint8_t)value;
        d->buffer[d->buf_pos + 1] = (uint8_t)(value >> 8);
        d->buf_pos += 2;
        if (d->buf_pos >= 512) {
            uint32_t lba;
            d->buf_pos = 0;
            if (!current_lba(d, &lba)) { abort_cmd(d, ER_IDNF); return; }
            start_job(d, JOB_STORE, lba);
        }
        break;
    case 1: d->features = v; break;
    case 2: d->count = v; break;
    case 3: d->lba0 = v; break;
    case 4: d->lba1 = v; break;
    case 5: d->lba2 = v; break;
    case 6: d->head = v; break;
    default: command(d, v); break;
    }
}

// ---- the image (core 0) ----

// a new image: allocated (contiguous if possible) without writing it all; the CP/M directory areas of the
// 8 MB slots of the SAPI BIOS (first 24 KB of each) get E5h, so B: and C: (and the others) start empty
static FRESULT create_image(ide_disk_t *d, const char *p, uint32_t mb) {
    static uint8_t e5[512];
    memset(e5, 0xE5, sizeof(e5));
    FRESULT fr = f_open(&d->fil, p, FA_READ | FA_WRITE | FA_CREATE_NEW);
    if (fr != FR_OK) return fr;
    FSIZE_t size = (FSIZE_t)mb << 20;
    fr = f_expand(&d->fil, size, 1);
    if (fr != FR_OK) fr = f_lseek(&d->fil, size);          // not contiguous: just make the file that long
    for (FSIZE_t slot = 0; fr == FR_OK && slot < size; slot += (FSIZE_t)8 << 20) {
        fr = f_lseek(&d->fil, slot);
        for (int i = 0; fr == FR_OK && i < 48; i++) {
            UINT bw;
            fr = f_write(&d->fil, e5, sizeof(e5), &bw);
        }
    }
    f_close(&d->fil);
    return fr;
}

static bool open_image(ide_disk_t *d) {
    FRESULT fr = f_open(&d->fil, d->path_, d->readonly ? FA_READ : (FA_READ | FA_WRITE));
    if (fr != FR_OK) return false;
    d->open_ = true;
    sd_health_track(&d->fil);
    return true;
}

bool ide_disk_open(ide_disk_t *d, const char *p, bool ro, uint32_t create_mb) {
    snprintf(d->path_, sizeof(d->path_), "0:/%s", p[0] == '/' ? p + 1 : p);
    d->readonly = ro;
    FILINFO fi;
    if (f_stat(d->path_, &fi) != FR_OK && create_mb) {
        char dir[64];
        strcpy(dir, d->path_);
        char *sl = strrchr(dir, '/');
        if (sl && sl > dir + 3) {
            *sl = 0;
            f_mkdir(dir);
        }
        uint32_t t = to_ms_since_boot(get_absolute_time());
        FRESULT fr = create_image(d, d->path_, create_mb);
        config_log("IDE: created %s, %lu MB (%lu ms, FatFs %d)", d->path_, (unsigned long)create_mb,
                   (unsigned long)(to_ms_since_boot(get_absolute_time()) - t), fr);
    }
    if (!open_image(d)) {
        config_problem("IDE: no image %s, the disk is not attached", d->path_);
        return false;
    }
    dpi_lock(d->lock);
    d->sectors = (uint32_t)(f_size(&d->fil) / 512);
    d->cyls = (int)(d->sectors / (HEADS * SPT));
    if (d->cyls > 16383) d->cyls = 16383;
    if (d->cyls < 1) d->cyls = 1;
    ide_disk_reset(d);
    d->present = true;
    dpi_unlock(d->lock);
    return true;
}

// BSY with no job: nothing clears it and the BIOS waits forever. The night test of 2026-10-20 had the Z80 twice in
// I_WT_NO_BUSY of ECBIHD after writes to C: (cause unknown); this tells that state from a job core 0 did not get to.
static void check_busy_alone(ide_disk_t *d) {
    if (!(d->status & ST_BSY) || d->busy_alone) return;
    dpi_lock(d->lock);
    bool alone = (d->status & ST_BSY) && d->job == JOB_NONE;
    uint8_t st = d->status;
    int xfer = d->xfer, pos = d->buf_pos, rem = d->remaining;
    dpi_unlock(d->lock);
    if (!alone) return;
    d->busy_alone = true;
    config_log("IDE: BSY without a sector job (status %02X, xfer %d, byte %d, %d sectors left)", st, xfer, pos, rem);
}

void ide_disk_poll(ide_disk_t *d) {
    int j = d->job;
    if (j == JOB_NONE) {
        check_busy_alone(d);
        return;
    }
    static uint8_t tmp[512];
    uint32_t lba = d->job_lba, t = time_us_32();
    if (t - d->job_us > d->wait_us_max) d->wait_us_max = t - d->job_us;
    bool ok = false;
    UINT n;
    if (j == JOB_LOAD) {
        ok = d->open_ && f_lseek(&d->fil, (FSIZE_t)lba * 512) == FR_OK && f_read(&d->fil, tmp, 512, &n) == FR_OK && n == 512;
        if (!ok && d->open_) sd_health_error("IDE read", (FRESULT)d->fil.err);
        t = time_us_32() - t;
        d->loads++;
        if (t > d->load_us_max) d->load_us_max = t;
        dpi_lock(d->lock);
        if (d->job == JOB_LOAD && d->job_lba == lba) {    // not reset meanwhile
            if (ok) {
                memcpy(d->buffer, tmp, 512);
                d->buf_pos = 0;
                d->status = ST_DRDY | ST_DSC | ST_DRQ;
            } else {
                abort_cmd(d, ER_UNC);
            }
            d->job = JOB_NONE;
        }
        dpi_unlock(d->lock);
    } else {
        dpi_lock(d->lock);
        memcpy(tmp, d->buffer, 512);
        dpi_unlock(d->lock);
        // whole aligned sectors go to the card at once (FatFs writes them directly, the file size stays)
        ok = d->readonly || (d->open_ && f_lseek(&d->fil, (FSIZE_t)lba * 512) == FR_OK &&
                          f_write(&d->fil, tmp, 512, &n) == FR_OK && n == 512);
        if (!ok && d->open_) sd_health_error("IDE write", (FRESULT)d->fil.err);
        t = time_us_32() - t;
        d->stores++;
        if (t > d->store_us_max) d->store_us_max = t;
        dpi_lock(d->lock);
        if (d->job == JOB_STORE && d->job_lba == lba) {
            if (!ok) {
                abort_cmd(d, ER_IDNF);
            } else {
                d->remaining--;
                advance_address(d);
                d->status = d->remaining > 0 ? (ST_DRDY | ST_DSC | ST_DRQ) : (ST_DRDY | ST_DSC);
                if (d->remaining <= 0) d->xfer = XFER_NONE;
            }
            d->job = JOB_NONE;
        }
        dpi_unlock(d->lock);
    }
    if (!ok) d->failures++;
}

void ide_disk_sd_leaving(ide_disk_t *d) {
    d->card_away = true;
    if (d->open_) {
        f_close(&d->fil);
        d->open_ = false;
    }
}

void ide_disk_sd_back(ide_disk_t *d) {
    d->card_away = false;
    if (d->present && !open_image(d)) config_problem("IDE: %s cannot be opened again", d->path_);
}

void ide_disk_print(ide_disk_t *d) {
    if (!d->present) {
        sh_line("disk", "none");
        return;
    }
    sh_line("disk", "%s, %lu MB%s%s", sh_path(d->path_), (unsigned long)(d->sectors / 2048), d->readonly ? ", read only" : "",
            d->card_away ? ", the SD card is on the PC" : "");
    if (d->failures) sh_line("errors", "%s%lu failed SD card accesses%s", sh_red(), (unsigned long)d->failures, sh_off());
    if (sh_detail()) {
        sh_line("IDE", "status %02X, %lu loads (max %lu us), %lu stores (max %lu us)", d->status, (unsigned long)d->loads,
                (unsigned long)d->load_us_max, (unsigned long)d->stores, (unsigned long)d->store_us_max);
        int job = d->job;
        sh_line("job", "%s%s, xfer %d, byte %d, %d sectors left; a job waited up to %lu us%s",
                job == JOB_LOAD ? "load" : job == JOB_STORE ? "store" : "none",
                job != JOB_NONE ? " (pending)" : "", d->xfer, d->buf_pos, d->remaining,
                (unsigned long)d->wait_us_max, d->busy_alone ? "; BSY without a job seen" : "");
    }
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *ide_disk_image(ide_disk_t *d) {
    return d->open_ ? d->path_ : NULL;
}
