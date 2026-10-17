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

static dpi_lock_t *lock;

// core 0
static FIL fil;
static bool open_;                      // the image is open
static bool card_away;                  // the SD card is lent to the PC
static char path_[64];
static bool readonly;

// shared (lock): registers, buffer, job
static volatile bool present;           // a disk is attached (an image was given and could be opened once)
static uint32_t sectors;
static int cyls;
static uint8_t error, features, count, lba0, lba1, lba2, head, status, devctl;
static uint8_t buffer[512];
static int buf_pos, xfer, remaining;
static volatile int job;
static uint32_t job_lba;

static uint32_t loads, stores, failures, load_us_max, store_us_max;

void ide_disk_init(dpi_lock_t *l) {
    lock = l;
}

// ---- registers (core 1, lock held) ----

void __not_in_flash_func(ide_disk_reset)(void) {
    error = 0x01;                       // diagnostic code: no error
    count = 1;
    lba0 = 1;
    lba1 = lba2 = 0;
    head = 0;
    status = ST_DRDY | ST_DSC;
    xfer = XFER_NONE;
    buf_pos = 0;
    remaining = 0;
    job = JOB_NONE;
}

static bool __not_in_flash_func(current_lba)(uint32_t *lba) {
    if (head & 0x40) {
        *lba = ((uint32_t)(head & 0x0F) << 24) | ((uint32_t)lba2 << 16) | ((uint32_t)lba1 << 8) | lba0;
    } else {                            // CHS: lba0 = sector (1-based), lba1/lba2 = cylinder
        uint32_t cyl = ((uint32_t)lba2 << 8) | lba1;
        if (lba0 == 0) return false;
        *lba = (cyl * HEADS + (head & 0x0F)) * SPT + (uint32_t)(lba0 - 1);
    }
    return *lba < sectors;
}

static void __not_in_flash_func(advance_address)(void) {
    uint32_t lba;
    if (!current_lba(&lba)) return;
    lba++;
    if (head & 0x40) {
        lba0 = (uint8_t)lba;
        lba1 = (uint8_t)(lba >> 8);
        lba2 = (uint8_t)(lba >> 16);
        head = (uint8_t)((head & 0xF0) | ((lba >> 24) & 0x0F));
    } else {
        uint32_t s = lba % SPT, t = lba / SPT, cyl = t / HEADS;
        lba0 = (uint8_t)(s + 1);
        head = (uint8_t)((head & 0xF0) | (t % HEADS));
        lba1 = (uint8_t)cyl;
        lba2 = (uint8_t)(cyl >> 8);
    }
}

static void __not_in_flash_func(abort_cmd)(uint8_t err) {
    error = err;
    status = ST_DRDY | ST_DSC | ST_ERR;
    xfer = XFER_NONE;
}

// a sector for core 0: BSY until it is done
static void __not_in_flash_func(start_job)(int kind, uint32_t lba) {
    job_lba = lba;
    status = ST_BSY | ST_DRDY | ST_DSC;
    job = kind;
}

static void put_string(int word, int words, const char *s) {
    size_t n = strlen(s);
    for (int i = 0; i < words * 2; i++) buffer[word * 2 + (i ^ 1)] = (uint8_t)(i < (int)n ? s[i] : ' ');
}

static void put_word(int word, uint16_t v) {
    buffer[word * 2] = (uint8_t)v;
    buffer[word * 2 + 1] = (uint8_t)(v >> 8);
}

static void identify(void) {
    memset(buffer, 0, sizeof(buffer));
    put_word(0, 0x0040);                // fixed disk
    put_word(1, (uint16_t)cyls);
    put_word(3, HEADS);
    put_word(6, SPT);
    put_string(10, 10, "DPI1L0001");
    put_string(23, 4, "1.0");
    put_string(27, 20, DPI_BOARD_NAME " IDE disk");
    put_word(47, 0x8001);
    put_word(49, 0x0200);               // LBA supported
    put_word(53, 0x0001);
    put_word(54, (uint16_t)cyls);
    put_word(55, HEADS);
    put_word(56, SPT);
    uint32_t chs = (uint32_t)cyls * HEADS * SPT;
    put_word(57, (uint16_t)chs);
    put_word(58, (uint16_t)(chs >> 16));
    put_word(60, (uint16_t)sectors);
    put_word(61, (uint16_t)(sectors >> 16));
}

static void command(uint8_t cmd) {
    uint32_t lba;
    error = 0;
    xfer = XFER_NONE;
    switch (cmd) {
    case 0xEC:                          // IDENTIFY DEVICE (built at once: no SD card work)
        identify();
        buf_pos = 0;
        remaining = 1;
        xfer = XFER_READ;
        status = ST_DRDY | ST_DSC | ST_DRQ;
        break;
    case 0x20: case 0x21:               // READ SECTORS
        remaining = count ? count : 256;
        if (!current_lba(&lba)) { abort_cmd(ER_IDNF); break; }
        buf_pos = 0;
        xfer = XFER_READ;
        start_job(JOB_LOAD, lba);
        break;
    case 0x30: case 0x31:               // WRITE SECTORS
        remaining = count ? count : 256;
        if (!current_lba(&lba)) { abort_cmd(ER_IDNF); break; }
        buf_pos = 0;
        xfer = XFER_WRITE;
        status = ST_DRDY | ST_DSC | ST_DRQ;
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
        if (cmd == 0xE5) count = 0xFF;            // active / idle
        status = ST_DRDY | ST_DSC;
        break;
    case 0x90:                                    // EXECUTE DEVICE DIAGNOSTIC
        error = 0x01;
        status = ST_DRDY | ST_DSC;
        break;
    default:
        abort_cmd(ER_ABRT);
        break;
    }
}

uint16_t __not_in_flash_func(ide_disk_read_reg)(bool cs1, int reg) {
    if (!present) return 0xFFFF;        // no drive: floating bus
    reg &= 7;
    if (!cs1) return reg == 6 ? status : 0xFF;   // alternate status; drive address not used
    if ((head & 0x10) && reg != 6) return 0x00;  // slave selected, not present
    switch (reg) {
    case 0: {
        if (xfer != XFER_READ || (status & ST_BSY)) return 0xFFFF;
        uint16_t w = (uint16_t)(buffer[buf_pos] | (buffer[buf_pos + 1] << 8));
        buf_pos += 2;
        if (buf_pos >= 512) {
            uint32_t lba;
            buf_pos = 0;
            remaining--;
            advance_address();
            if (remaining > 0 && current_lba(&lba)) {
                start_job(JOB_LOAD, lba);
            } else {
                xfer = XFER_NONE;
                status = ST_DRDY | ST_DSC;
            }
        }
        return w;
    }
    case 1: return error;
    case 2: return count;
    case 3: return lba0;
    case 4: return lba1;
    case 5: return lba2;
    case 6: return head;
    default: return status;
    }
}

void __not_in_flash_func(ide_disk_write_reg)(bool cs1, int reg, uint16_t value) {
    if (!present) return;
    reg &= 7;
    uint8_t v = (uint8_t)value;
    if (!cs1) {
        if (reg == 6) {
            if ((v & 0x04) && !(devctl & 0x04)) ide_disk_reset();     // SRST
            devctl = v;
        }
        return;
    }
    switch (reg) {
    case 0:
        if (xfer != XFER_WRITE || (status & ST_BSY)) return;
        buffer[buf_pos] = (uint8_t)value;
        buffer[buf_pos + 1] = (uint8_t)(value >> 8);
        buf_pos += 2;
        if (buf_pos >= 512) {
            uint32_t lba;
            buf_pos = 0;
            if (!current_lba(&lba)) { abort_cmd(ER_IDNF); return; }
            start_job(JOB_STORE, lba);
        }
        break;
    case 1: features = v; break;
    case 2: count = v; break;
    case 3: lba0 = v; break;
    case 4: lba1 = v; break;
    case 5: lba2 = v; break;
    case 6: head = v; break;
    default: command(v); break;
    }
}

// ---- the image (core 0) ----

// a new image: allocated (contiguous if possible) without writing it all; the CP/M directory areas of the
// 8 MB slots of the SAPI BIOS (first 24 KB of each) get E5h, so B: and C: (and the others) start empty
static FRESULT create_image(const char *p, uint32_t mb) {
    static uint8_t e5[512];
    memset(e5, 0xE5, sizeof(e5));
    FRESULT fr = f_open(&fil, p, FA_READ | FA_WRITE | FA_CREATE_NEW);
    if (fr != FR_OK) return fr;
    FSIZE_t size = (FSIZE_t)mb << 20;
    fr = f_expand(&fil, size, 1);
    if (fr != FR_OK) fr = f_lseek(&fil, size);          // not contiguous: just make the file that long
    for (FSIZE_t slot = 0; fr == FR_OK && slot < size; slot += (FSIZE_t)8 << 20) {
        fr = f_lseek(&fil, slot);
        for (int i = 0; fr == FR_OK && i < 48; i++) {
            UINT bw;
            fr = f_write(&fil, e5, sizeof(e5), &bw);
        }
    }
    f_close(&fil);
    return fr;
}

static bool open_image(void) {
    FRESULT fr = f_open(&fil, path_, readonly ? FA_READ : (FA_READ | FA_WRITE));
    if (fr != FR_OK) return false;
    open_ = true;
    sd_health_track(&fil);
    return true;
}

bool ide_disk_open(const char *p, bool ro, uint32_t create_mb) {
    snprintf(path_, sizeof(path_), "0:/%s", p[0] == '/' ? p + 1 : p);
    readonly = ro;
    FILINFO fi;
    if (f_stat(path_, &fi) != FR_OK && create_mb) {
        char dir[64];
        strcpy(dir, path_);
        char *sl = strrchr(dir, '/');
        if (sl && sl > dir + 3) {
            *sl = 0;
            f_mkdir(dir);
        }
        uint32_t t = to_ms_since_boot(get_absolute_time());
        FRESULT fr = create_image(path_, create_mb);
        config_log("IDE: created %s, %lu MB (%lu ms, FatFs %d)", path_, (unsigned long)create_mb,
                   (unsigned long)(to_ms_since_boot(get_absolute_time()) - t), fr);
    }
    if (!open_image()) {
        config_problem("IDE: no image %s, the disk is not attached", path_);
        return false;
    }
    dpi_lock(lock);
    sectors = (uint32_t)(f_size(&fil) / 512);
    cyls = (int)(sectors / (HEADS * SPT));
    if (cyls > 16383) cyls = 16383;
    if (cyls < 1) cyls = 1;
    ide_disk_reset();
    present = true;
    dpi_unlock(lock);
    return true;
}

void ide_disk_poll(void) {
    int j = job;
    if (j == JOB_NONE) return;
    static uint8_t tmp[512];
    uint32_t lba = job_lba, t = time_us_32();
    bool ok = false;
    UINT n;
    if (j == JOB_LOAD) {
        ok = open_ && f_lseek(&fil, (FSIZE_t)lba * 512) == FR_OK && f_read(&fil, tmp, 512, &n) == FR_OK && n == 512;
        if (!ok && open_) sd_health_error("IDE read", (FRESULT)fil.err);
        t = time_us_32() - t;
        loads++;
        if (t > load_us_max) load_us_max = t;
        dpi_lock(lock);
        if (job == JOB_LOAD && job_lba == lba) {    // not reset meanwhile
            if (ok) {
                memcpy(buffer, tmp, 512);
                buf_pos = 0;
                status = ST_DRDY | ST_DSC | ST_DRQ;
            } else {
                abort_cmd(ER_UNC);
            }
            job = JOB_NONE;
        }
        dpi_unlock(lock);
    } else {
        dpi_lock(lock);
        memcpy(tmp, buffer, 512);
        dpi_unlock(lock);
        // whole aligned sectors go to the card at once (FatFs writes them directly, the file size stays)
        ok = readonly || (open_ && f_lseek(&fil, (FSIZE_t)lba * 512) == FR_OK &&
                          f_write(&fil, tmp, 512, &n) == FR_OK && n == 512);
        if (!ok && open_) sd_health_error("IDE write", (FRESULT)fil.err);
        t = time_us_32() - t;
        stores++;
        if (t > store_us_max) store_us_max = t;
        dpi_lock(lock);
        if (job == JOB_STORE && job_lba == lba) {
            if (!ok) {
                abort_cmd(ER_IDNF);
            } else {
                remaining--;
                advance_address();
                status = remaining > 0 ? (ST_DRDY | ST_DSC | ST_DRQ) : (ST_DRDY | ST_DSC);
                if (remaining <= 0) xfer = XFER_NONE;
            }
            job = JOB_NONE;
        }
        dpi_unlock(lock);
    }
    if (!ok) failures++;
}

void ide_disk_sd_leaving(void) {
    card_away = true;
    if (open_) {
        f_close(&fil);
        open_ = false;
    }
}

void ide_disk_sd_back(void) {
    card_away = false;
    if (present && !open_image()) config_problem("IDE: %s cannot be opened again", path_);
}

void ide_disk_print(void) {
    if (!present) {
        sh_line("disk", "none");
        return;
    }
    sh_line("disk", "%s, %lu MB%s%s", sh_path(path_), (unsigned long)(sectors / 2048), readonly ? ", read only" : "",
            card_away ? ", the SD card is on the PC" : "");
    if (failures) sh_line("errors", "%s%lu failed SD card accesses%s", sh_red(), (unsigned long)failures, sh_off());
    if (sh_detail()) {
        sh_line("IDE", "status %02X, %lu loads (max %lu us), %lu stores (max %lu us)", status, (unsigned long)loads,
                (unsigned long)load_us_max, (unsigned long)stores, (unsigned long)store_us_max);
    }
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *ide_disk_image(void) {
    return open_ ? path_ : NULL;
}
