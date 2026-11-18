// PMD32-SD floppy drive emulator, see pmd32.h. The protocol part follows SAPIemu src/chips/pmd32sd.cpp (itself a
// line by line state machine of pmd32.c of firmware v3.2, Roman Bórik 2012); the file part is FatFs.
// Core 0: the protocol (run) in a timer interrupt, the SD card work (FatFs) in the main loop (pmd32_poll), see tick().
// The 8255 is shared with core 1: the interrupt holds its lock for each whole pass.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "ff.h"
#include "koi8.h"
#include "pmd32.h"
#include "shell.h"

#define PRESENTATION 0xAA
#define ACK 0x33
#define NAK 0x99
#define SEND_TIMEOUT 30u                // ms, as the firmware
#define SEND_PRESENT_TIMEOUT 15u
#define SEND_ACK_TIMEOUT 500u
#define WAIT_PRESENT_TIMEOUT 10u
#define WAIT_COMMAND_TIMEOUT 30u
#define WAIT_BYTE_TIMEOUT 5u
#define SECTOR_SIZE 128
#define PHYSICAL_SECTOR_SIZE 512
#define PATH_MAX_PMD 64                 // the firmware keeps paths of up to 63 characters

enum { FW_NO_TRANSFER = 0, FW_SEND_DATA = 1, FW_RECEIVE_DATA = 2, FW_FORMAT = 3, FW_ERROR = -1 };
enum { OP_READ, OP_READ_EX, OP_CRC_CHECK, OP_SEND, OP_DELAY };

typedef struct {
    FIL f;
    bool open;                          // the file is open (false while the SD card is lent to the PC)
    char path[PATH_MAX_PMD];            // relative to the root, "" = no image
    bool wp;
    uint8_t tracks, sectors, phys;      // tracks 0 = 256
} drive_t;

static i8255_t *ppi;
static dpi_lock_t *lock;
static char root[24];
static drive_t drives[PMD32_DRIVES];
static bool card_away;                  // the SD card is lent to the PC

// resumable state: no locals in run() (they would not survive a return)
static int pt;
static int op_kind, op_stage;
static uint32_t op_ms, op_start;
static bool op_ok;
static uint8_t op_byte;
static uint8_t command, crc, val;
static int op;
static uint8_t drvnum, sector, track;
static uint16_t length, temp, idx;
static uint8_t buffer[640];
static char cur_dir[PATH_MAX_PMD];      // UTF-8, relative to the root
static DIR listing_dir;
static int listing_state;               // 0 none, 1 "[..]" next, 2 entries, 3 end

// SD card work asked by run() (timer interrupt) and done by pmd32_poll (main loop): FatFs is not reentrant and its
// calls take ms. Asked only after the ACK of a command, where the BIOS waits ~15 s for the result (ECMON
// ReadAckErr/WaitErrT15); between the bytes it waits only ~5 ms (IsIntra).
enum { J_REPLY, J_STORE };
static volatile bool job_pending;
static int job;
static uint8_t job_val;
static uint32_t job_t0, jobs, job_wait_max_us;

static uint32_t commands, sectors_read, sectors_written, errors;
static uint32_t read_us, read_max_us, write_us, write_max_us;   // time on the SD card (FatFs)

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static void full_path(const char *rel, char *out, size_t size) {
    if (rel[0]) snprintf(out, size, "%s/%s", root, rel);
    else snprintf(out, size, "%s", root);
}

// ---- images.cfg ----

static bool cfg_open(FIL *f) {
    char p[48];
    full_path("images.cfg", p, sizeof(p));
    return f_open(f, p, FA_READ) == FR_OK;
}

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\r' || s[n - 1] == '\n' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
    size_t a = strspn(s, " \t");
    if (a) memmove(s, s + a, strlen(s + a) + 1);
}

// the default image for drive A: the line "*NAME" of images.cfg
static bool default_image(char *out, size_t size) {
    static FIL f;
    static char line[80];
    bool found = false;
    if (!cfg_open(&f)) return false;
    while (!found && f_gets(line, sizeof(line), &f)) {
        trim(line);
        if (line[0] == '*') {
            strncpy(out, line + 1, size - 1);
            out[size - 1] = 0;
            trim(out);
            found = true;
        }
    }
    f_close(&f);
    return found;
}

// geometry from the extension: lines "EXT TRACKS SPT [PHYS]" of images.cfg
static int check_image_type(const char *name, uint8_t *trks, uint8_t *secs, uint8_t *fsec) {
    const char *dot = strrchr(name, '.');
    static FIL f;
    static char line[80];
    if (!dot) return PMD32_UI;
    if (!cfg_open(&f)) return PMD32_CM;
    int rv = PMD32_UI;
    while (f_gets(line, sizeof(line), &f)) {
        trim(line);
        if (!line[0]) break;            // the firmware stops at the first empty line
        if (line[0] == '*') continue;
        if (strlen(line) > 32) { rv = PMD32_CC; break; }
        char e[40];
        int a = -1, b = -1, c = 0;
        int n = sscanf(line, "%39s %d %d %d", e, &a, &b, &c);
        if (n < 1 || strcasecmp(e, dot + 1) != 0) continue;
        if (n < 3 || a < 0 || a > 256 || b < 1 || b > 64 || c < 0 || c > 7) { rv = PMD32_CC; break; }
        *trks = (uint8_t)a;             // 256 is kept as 0
        *secs = (uint8_t)b;
        *fsec = (uint8_t)c;
        rv = PMD32_OK;
        break;
    }
    f_close(&f);
    return rv;
}

// a path inside the PMD32 folder: '/' separated, no "..", ".", empty parts, ':' or '\' (the Z80 must not reach
// other files of our SD card, as the real device only sees its own card)
static bool safe_path(const char *rel, bool allow_dirs) {
    size_t n = strlen(rel);
    if (n == 0 || n >= PATH_MAX_PMD) return false;
    const char *p = rel;
    while (true) {
        const char *end = strchr(p, '/');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len == 0 || (len == 1 && p[0] == '.') || (len == 2 && p[0] == '.' && p[1] == '.')) return false;
        for (size_t i = 0; i < len; i++) {
            unsigned char c = (unsigned char)p[i];
            if (c < 0x20 || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|')
                return false;
        }
        if (!end) return true;
        if (!allow_dirs) return false;
        p = end + 1;
    }
}

// ---- drives ----

static void close_drive(drive_t *d) {
    if (d->open) {
        f_close(&d->f);
        d->open = false;
    }
}

static int open_drive(int drive) {
    drive_t *d = &drives[drive];
    uint8_t t, s, f;
    int rv = check_image_type(d->path, &t, &s, &f);
    if (rv != PMD32_OK) return rv;
    char p[96];
    full_path(d->path, p, sizeof(p));
    FRESULT fr = f_open(&d->f, p, FA_READ | FA_WRITE);
    if (fr == FR_DENIED || fr == FR_WRITE_PROTECTED) {      // a read-only file
        fr = f_open(&d->f, p, FA_READ);
        if (fr == FR_OK) d->wp = true;
    }
    if (fr != FR_OK) return PMD32_NF;
    d->open = true;
    d->tracks = t;
    d->sectors = s;
    d->phys = f;
    return PMD32_OK;
}

void pmd32_eject(int drive) {
    if (drive < 0 || drive >= PMD32_DRIVES) return;
    close_drive(&drives[drive]);
    drives[drive].path[0] = 0;
}

int pmd32_mount(int drive, const char *path, bool wp) {
    if (drive < 0 || drive >= PMD32_DRIVES) return PMD32_BD;
    pmd32_eject(drive);
    if (!safe_path(path, true)) return PMD32_NF;
    drive_t *d = &drives[drive];
    strcpy(d->path, path);
    d->wp = wp;
    if (card_away) return PMD32_OK;     // opened when the card comes back
    int rv = open_drive(drive);
    if (rv != PMD32_OK) d->path[0] = 0;
    return rv;
}

void pmd32_sd_leaving(void) {
    card_away = true;
    for (int i = 0; i < PMD32_DRIVES; i++) close_drive(&drives[i]);
    if (listing_state) {
        f_closedir(&listing_dir);
        listing_state = 0;
    }
}

void pmd32_sd_back(void) {
    card_away = false;
    for (int i = 0; i < PMD32_DRIVES; i++) {
        if (drives[i].path[0] && open_drive(i) != PMD32_OK) {
            printf("[pmd32] %c: %s cannot be opened again\n", 'A' + i, drives[i].path);
        }
    }
}

void __attribute__((weak)) pmd32_drive_changed(int drive, const char *path, bool wp) {
    (void)drive;
    (void)path;
    (void)wp;
}

// ---- sectors ----

static bool prepare_sector_sd(void);

static bool prepare_sector(void) {
    uint32_t t = time_us_32();
    bool ok = prepare_sector_sd();
    t = time_us_32() - t;
    read_us += t;
    if (t > read_max_us) read_max_us = t;
    return ok;
}

static bool prepare_sector_sd(void) {
    if (drvnum >= PMD32_DRIVES) return false;
    drive_t *d = &drives[drvnum];
    if (!d->open || sector >= d->sectors || (d->tracks != 0 && track >= d->tracks)) return false;
    FSIZE_t seek = ((FSIZE_t)track * d->sectors + sector) * SECTOR_SIZE;
    UINT br;
    if (f_lseek(&d->f, seek) != FR_OK || f_read(&d->f, buffer, SECTOR_SIZE, &br) != FR_OK) return false;
    if (br != SECTOR_SIZE) return false;
    sectors_read++;
    return true;
}

static bool write_sector_sd(void);

static bool write_sector(void) {
    uint32_t t = time_us_32();
    bool ok = write_sector_sd();
    t = time_us_32() - t;
    write_us += t;
    if (t > write_max_us) write_max_us = t;
    return ok;
}

static bool write_sector_sd(void) {
    drive_t *d = &drives[drvnum];
    uint32_t size;
    if (command == 'S') {
        sector &= 0x3C;
        size = PHYSICAL_SECTOR_SIZE;
    } else if (command == 'T' || command == 'W') {
        size = SECTOR_SIZE;
    } else {                            // 'F': the whole track
        size = (uint32_t)d->sectors * SECTOR_SIZE;
        sector = 0;
        memset(buffer, 0xE5, sizeof(buffer));
    }
    if (!d->open || sector >= d->sectors || (d->tracks != 0 && track >= d->tracks)) return false;
    FSIZE_t seek = ((FSIZE_t)track * d->sectors + sector) * SECTOR_SIZE;
    if (f_lseek(&d->f, seek) != FR_OK) return false;
    while (size > 0) {
        UINT n = size > PHYSICAL_SECTOR_SIZE ? PHYSICAL_SECTOR_SIZE : size, bw;
        if (f_write(&d->f, buffer, n, &bw) != FR_OK || bw != n) return false;
        size -= n;
    }
    sectors_written++;
    return f_sync(&d->f) == FR_OK;      // on the card at once: SAPI may be switched off any time
}

static int create_image(const char *name) {
    if (!safe_path(name, false)) return PMD32_CE;
    uint8_t t, s, f;
    int rv = check_image_type(name, &t, &s, &f);
    if (rv != PMD32_OK) return rv;
    char rel[PATH_MAX_PMD + 32], p[128];
    if (cur_dir[0]) snprintf(rel, sizeof(rel), "%s/%s", cur_dir, name); else snprintf(rel, sizeof(rel), "%s", name);
    full_path(rel, p, sizeof(p));
    static FIL nf;
    if (f_open(&nf, p, FA_WRITE | FA_CREATE_NEW) != FR_OK) return PMD32_CE;   // also: the name exists
    static uint8_t e5[512];
    memset(e5, 0xE5, sizeof(e5));
    uint32_t size = (uint32_t)s * SECTOR_SIZE * (t == 0 ? 256u : t);
    FRESULT fr = FR_OK;
    while (size > 0 && fr == FR_OK) {
        UINT n = size > sizeof(e5) ? sizeof(e5) : size, bw;
        fr = f_write(&nf, e5, n, &bw);
        size -= n;
    }
    f_close(&nf);
    return fr == FR_OK ? PMD32_OK : PMD32_CE;
}

// next name of the listing (command L) into buffer: LEN, name in KOI-8cs2; directories as "[name]"
static void listing_next(void) {
    static FILINFO fno;
    static uint8_t koi[256];
    buffer[0] = 0;
    length = 1;
    if (listing_state == 1) {
        listing_state = 2;
        memcpy(buffer + 1, "[..]", 4);
        buffer[0] = 4;
        length = 5;
        return;
    }
    while (listing_state == 2) {
        if (f_readdir(&listing_dir, &fno) != FR_OK || !fno.fname[0]) {
            f_closedir(&listing_dir);
            listing_state = 3;
            return;
        }
        if (fno.fname[0] == '.' || (fno.fattrib & (AM_HID | AM_SYS))) continue;
        size_t n = utf8_to_koi8(fno.fname, koi, sizeof(koi));
        bool dir = (fno.fattrib & AM_DIR) != 0;
        if (n + (dir ? 2 : 0) > sizeof(buffer) - 2) n = sizeof(buffer) - 4;
        uint8_t *o = buffer + 1;
        if (dir) *o++ = '[';
        memcpy(o, koi, n);
        o += n;
        if (dir) *o++ = ']';
        buffer[0] = (uint8_t)(o - buffer - 1);
        length = (uint16_t)(o - buffer);
        return;
    }
}

static void listing_start(void) {
    if (listing_state == 2) f_closedir(&listing_dir);
    listing_state = 3;
    char p[96];
    full_path(cur_dir, p, sizeof(p));
    if (!card_away && f_opendir(&listing_dir, p) == FR_OK) listing_state = cur_dir[0] ? 1 : 2;
}

// M: change directory (case does not matter, ".." = up)
static uint8_t change_dir(const char *name) {
    if (!strcmp(name, "..")) {
        char *sl = strrchr(cur_dir, '/');
        if (sl) *sl = 0; else cur_dir[0] = 0;
        return PMD32_OK;
    }
    if (!strcmp(name, ".")) return PMD32_OK;
    if (!safe_path(name, false)) return PMD32_NF;
    char rel[PATH_MAX_PMD + 64], p[160];
    if (cur_dir[0]) snprintf(rel, sizeof(rel), "%s/%s", cur_dir, name); else snprintf(rel, sizeof(rel), "%s", name);
    full_path(rel, p, sizeof(p));
    static FILINFO fno;
    if (card_away || f_stat(p, &fno) != FR_OK || !(fno.fattrib & AM_DIR)) return PMD32_NF;
    size_t need = strlen(cur_dir) + 1 + strlen(fno.fname);
    if (need >= PATH_MAX_PMD) return PMD32_TL;
    if (cur_dir[0]) strcat(cur_dir, "/");
    strcat(cur_dir, fno.fname);         // the name as the card has it
    return PMD32_OK;
}

// ---- primitive operations of the main sequence (in the timer interrupt, which holds the lock of the 8255) ----

static void start_op(int kind, uint8_t value, uint32_t ms) {
    op_kind = kind;
    op_ms = ms;
    op_stage = 0;
    op_ok = false;
    op_start = now_ms();
    if (kind == OP_SEND) {
        i8255_strobe_a(ppi, value);
    }
}

static bool expired(void) {
    return now_ms() - op_start >= op_ms;
}

static void strobe(uint8_t v) {
    i8255_strobe_a(ppi, v);
}

// true when the operation finished (op_ok tells the result)
static bool op_step(void) {
    bool full;
    switch (op_kind) {
    case OP_DELAY:
        if (!expired()) return false;
        op_ok = true;
        return true;
    case OP_SEND:
        full = i8255_a_input_full(ppi);
        if (op_ms == 0 || !full) { op_ok = true; return true; }
        if (expired()) { op_ok = false; return true; }
        return false;
    case OP_READ:
    case OP_READ_EX:
        full = i8255_a_output_full(ppi);
        if (full) op_byte = i8255_ack_a(ppi);
        if (full) {
            if (op_kind == OP_READ_EX) crc ^= op_byte;
            op_ok = true;
            return true;
        }
        if (!expired()) return false;
        if (op_kind == OP_READ_EX) strobe(NAK);
        op_ok = false;
        return true;
    case OP_CRC_CHECK:
        if (op_stage == 0) {
            full = i8255_a_output_full(ppi);
            if (full) op_byte = i8255_ack_a(ppi);
            if (full) {
                crc ^= op_byte;
                if (crc == 0) {
                    strobe(ACK);
                    op_stage = 1;
                    op_start = now_ms();
                    op_ms = SEND_ACK_TIMEOUT;
                    return false;
                }
                strobe(NAK);
                op_ok = false;
                return true;
            }
            if (!expired()) return false;
            strobe(NAK);
            op_ok = false;
            return true;
        }
        full = i8255_a_input_full(ppi);
        if (!full) { op_ok = true; return true; }
        if (expired()) {
            strobe(NAK);
            op_ok = false;
            return true;
        }
        return false;
    }
    return true;
}

// Resumable main loop: DO() returns from run() until the operation finishes, the next call goes on from there.
#define PT_BEGIN() switch (pt) { case 0:
#define PT_END() } pt = 0;
#define DO(kind, value, ms) do { start_op(kind, value, ms); pt = __LINE__; /* fall through */ case __LINE__: if (!op_step()) return; } while (0)
// SD card work by the main loop (pmd32_poll): run() returns until it is done
#define SD(kind) do { job = (kind); job_t0 = time_us_32(); __dmb(); job_pending = true; pt = __LINE__; /* fall through */ case __LINE__: if (job_pending) return; __dmb(); } while (0)

// J_REPLY: the data of G, K, L, P or of a sector into buffer and length; job_val PMD32_OK, PMD32_BD (G, P) or
// PMD32_RE (the sector could not be read)
static void reply(void) {
    job_val = PMD32_OK;
    if (command == 'G') {
        if (drvnum >= PMD32_DRIVES) {
            job_val = PMD32_BD;
            return;
        }
        memset(buffer, 0, sizeof(buffer));
        buffer[1] = drives[drvnum].wp ? 1 : 0;
        length = (uint16_t)utf8_to_koi8(drives[drvnum].path, buffer + 3, 64);
        buffer[2] = (uint8_t)length;
        length += 3;
    } else if (command == 'K') {
        length = (uint16_t)utf8_to_koi8(cur_dir, buffer + 1, 64);
        buffer[0] = (uint8_t)length;
        length++;
    } else if (command == 'L') {
        if (val == 0) listing_start();
        listing_next();
    } else if (command == 'P') {
        if (drvnum >= PMD32_DRIVES) {
            job_val = PMD32_BD;
            return;
        }
        drive_t *d = &drives[drvnum];
        buffer[0] = d->open ? d->tracks : 0;
        buffer[1] = d->open ? d->sectors : 0;
        buffer[2] = d->open ? d->phys : 0;
        length = 3;
    } else if (!prepare_sector()) {
        errors++;
        job_val = PMD32_RE;
    }
}

// J_STORE: what came with M, H, N, or the data of T, W, S (F: the track) onto the SD card; job_val = the result
static void store(void) {
    static char name[PATH_MAX_PMD * 3];     // UTF-8 of a KOI-8cs2 name
    if (command == 'M') {
        buffer[idx] = 0;
        koi8_to_utf8(buffer, name, sizeof(name));
        job_val = change_dir(name);
    } else if (command == 'H' || command == 'N') {
        buffer[idx] = 0;
        if (command == 'H' && drvnum >= PMD32_DRIVES) {
            job_val = PMD32_BD;
        } else if (command == 'H' && buffer[0] == 0xFF) {
            drives[drvnum].wp = sector != 0;
            pmd32_drive_changed(drvnum, drives[drvnum].path, drives[drvnum].wp);
            job_val = PMD32_OK;
        } else if (length == 0) {
            if (command == 'H') {
                pmd32_eject(drvnum);
                pmd32_drive_changed(drvnum, "", false);
                job_val = PMD32_OK;
            } else {
                job_val = PMD32_CE;
            }
        } else if (strlen(cur_dir) + 1 + length >= PATH_MAX_PMD) {
            job_val = PMD32_TL;
        } else {
            koi8_to_utf8(buffer, name, sizeof(name));
            if (command == 'H') {
                static char rel[PATH_MAX_PMD * 4];
                if (cur_dir[0]) snprintf(rel, sizeof(rel), "%s/%s", cur_dir, name);
                else snprintf(rel, sizeof(rel), "%s", name);
                job_val = (uint8_t)pmd32_mount(drvnum, rel, sector != 0);
                if (job_val == PMD32_OK) pmd32_drive_changed(drvnum, rel, sector != 0);
            } else {
                job_val = (uint8_t)create_image(name);
            }
        }
    } else if (command != 'U' && drives[drvnum < PMD32_DRIVES ? drvnum : 0].wp) {
        job_val = PMD32_WP;
    } else if (command == 'U' || write_sector()) {
        job_val = PMD32_OK;
    } else {
        errors++;
        job_val = (command == 'F') ? PMD32_FE : PMD32_WE;
    }
}

static void run(void) {
    PT_BEGIN();
    for (;;) {
        DO(OP_SEND, PRESENTATION, SEND_PRESENT_TIMEOUT);
        if (!op_ok) continue;
        DO(OP_READ, 0, WAIT_PRESENT_TIMEOUT);
        if (!op_ok || op_byte != PRESENTATION) continue;

        for (;;) {
            DO(OP_READ, 0, WAIT_COMMAND_TIMEOUT);
            if (!op_ok) break;
            command = op_byte;
            if (command == PRESENTATION) continue;
            commands++;
            crc = command;
            op = FW_NO_TRANSFER;

            if (command == 'B' || command == '*' || command == '@' || command == 'K') {
                DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                if (op_ok) {
                    if (command == 'B') {
                        drvnum = 0; track = 0; sector = 0;
                        op = FW_SEND_DATA;
                        length = SECTOR_SIZE;
                    } else if (command == 'K') {
                        op = FW_SEND_DATA;
                    }
                } else {
                    op = FW_ERROR;
                }
            } else if (command == 'Q' || command == 'R' || command == 'F' ||
                       command == 'T' || command == 'W' || command == 'S') {
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);           // drive + sector
                if (!op_ok) { op = FW_ERROR; goto after_parse; }
                drvnum = (uint8_t)(op_byte >> 6);
                if (drvnum == 1 || drvnum == 2) drvnum ^= 3;    // the firmware swaps codes 01 and 10
                sector = op_byte & 0x3F;
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);           // track
                if (!op_ok) { op = FW_ERROR; goto after_parse; }
                track = op_byte;
                if (command == 'Q' || command == 'R' || command == 'F') {
                    DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                    if (!op_ok) { op = FW_ERROR; goto after_parse; }
                    if (command == 'F') op = FW_FORMAT;
                    else { op = FW_SEND_DATA; length = SECTOR_SIZE; }
                } else {
                    op = FW_RECEIVE_DATA;
                    length = (command == 'S') ? PHYSICAL_SECTOR_SIZE + 1 : SECTOR_SIZE;
                }
            } else if (command == 'I' || command == 'G' || command == 'L' || command == 'P') {
                op = FW_ERROR;
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                if (op_ok) {
                    val = op_byte;
                    if (command != 'L') drvnum = val;   // L: the listing starts in reply() (SD card, after the ACK)
                    DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                    if (op_ok) op = (command != 'I') ? FW_SEND_DATA : FW_NO_TRANSFER;
                }
            } else if (command == 'H' || command == 'M' || command == 'N') {
                op = FW_ERROR;
                if (command == 'H') {
                    DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                    if (!op_ok) goto after_parse;
                    drvnum = op_byte;
                    DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                    if (!op_ok) goto after_parse;
                    sector = op_byte;           // the write protect flag
                }
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                if (op_ok) { length = op_byte; op = FW_RECEIVE_DATA; }
            } else if (command == 'U' || command == 'C' || command == 'J') {
                // PMD 32 RAM access: not implemented in the firmware either
                op = FW_ERROR;
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                if (!op_ok) goto after_parse;
                DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                if (!op_ok) goto after_parse;
                if (command == 'J') {
                    DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                    if (op_ok) op = FW_NO_TRANSFER;
                } else {
                    DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                    if (!op_ok) goto after_parse;
                    length = (uint16_t)(op_byte << 8);
                    DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                    if (!op_ok) goto after_parse;
                    length |= op_byte;
                    if (command == 'C') {
                        DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                        if (op_ok) op = FW_SEND_DATA;
                    } else {
                        op = FW_RECEIVE_DATA;
                    }
                }
            } else {
                op = FW_ERROR;                  // unknown command: no answer, back to the presentation
            }
        after_parse:

            if (op == FW_NO_TRANSFER) {
                if (command == 'I' && drvnum >= PMD32_DRIVES) {
                    DO(OP_SEND, PMD32_BD, SEND_TIMEOUT);
                    op = FW_ERROR;
                } else {
                    DO(OP_SEND, PMD32_OK, SEND_TIMEOUT);
                    if (!op_ok) op = FW_ERROR;
                }
            } else if (op == FW_SEND_DATA) {
                if (command != 'C') {
                    SD(J_REPLY);
                    if (job_val != PMD32_OK) {
                        DO(OP_SEND, job_val, SEND_TIMEOUT);
                        op = FW_ERROR;
                    } else if (command != 'G' && command != 'K' && command != 'L') {
                        DO(OP_SEND, PMD32_OK, SEND_TIMEOUT);    // P and the sectors: the result first
                        if (!op_ok) op = FW_ERROR;
                    }
                }

                if (op != FW_ERROR) {
                    crc = 0;
                    for (idx = 0; idx < length; idx++) {
                        val = (command == 'C') ? 0xAA : buffer[idx];
                        crc ^= val;
                        DO(OP_SEND, val, SEND_TIMEOUT);
                        if (!op_ok) { op = FW_ERROR; break; }
                    }
                    if (op != FW_ERROR) {
                        DO(OP_SEND, crc, SEND_TIMEOUT);
                        if (!op_ok) op = FW_ERROR;
                    }
                }
            } else if (op == FW_RECEIVE_DATA || op == FW_FORMAT) {
                idx = 0;
                if (op == FW_RECEIVE_DATA) {
                    if (command == 'H' && length == 0xFF) {
                        buffer[idx++] = 0xFF;
                        length = 0;
                    }
                    for (temp = length; temp > 0; temp--) {
                        DO(OP_READ_EX, 0, WAIT_BYTE_TIMEOUT);
                        if (!op_ok) { op = FW_ERROR; break; }
                        if (command != 'U' && idx < sizeof(buffer) - 1) buffer[idx++] = op_byte;
                    }
                    if (op != FW_ERROR) {
                        DO(OP_CRC_CHECK, 0, WAIT_BYTE_TIMEOUT);
                        if (!op_ok) op = FW_ERROR;
                    }
                }

                if (op != FW_ERROR) {
                    SD(J_STORE);
                    val = job_val;
                    if (command == 'F' && val == PMD32_OK) {
                        DO(OP_DELAY, 0, 200);
                    }
                    DO(OP_SEND, val, SEND_TIMEOUT);
                    if (!op_ok) op = FW_ERROR;
                }
            }

            if (op == FW_ERROR) break;
        }
    }
    PT_END();
}

// The byte exchange with the Z80 (the BIOS waits ~5 ms per byte, then tries the command again, 4x, then
// "R/W err!" and a key): a timer interrupt on core 0, so that long work of the main loop cannot hold it up (SD card
// writes take 5-9 ms each, 'bench check' and 'ramdisk save' tens of ms: 2026-10-19 the night soak hung 30x in DIR D:
// while run() was polled from the main loop). One pass holds the lock of the 8255; when it is taken (core 1, or the
// main loop of core 0 under this interrupt) the pass is left to the next tick. A pass waiting for the SD card does
// nothing. The BIOS loop takes ~90 us per byte (measured 2026-10-15), the tick adds ~TICK_US/2 to it.
#define TICK_US 20
static repeating_timer_t timer;
static bool timer_on;
static uint32_t ticks_locked, tick_max_us;

static bool tick(repeating_timer_t *rt) {
    (void)rt;
    if (!dpi_trylock(lock)) {           // test first: never stores while it is taken (dpi_lock.h, 2026-10-20)
        ticks_locked++;
        return true;
    }
    uint32_t t = time_us_32();
    run();
    dpi_unlock(lock);
    t = time_us_32() - t;
    if (t > tick_max_us) tick_max_us = t;
    return true;
}

// Main loop: the SD card work asked by run(). The timer starts on the first call (the drives are mounted by then).
void pmd32_poll(void) {
    if (!ppi) return;
    if (!timer_on) timer_on = add_repeating_timer_us(-TICK_US, tick, NULL, &timer);
    if (!job_pending) return;
    __dmb();
    uint32_t waited = time_us_32() - job_t0;
    if (waited > job_wait_max_us) job_wait_max_us = waited;
    if (job == J_REPLY) reply();
    else store();
    jobs++;
    __dmb();
    job_pending = false;
}

void pmd32_init(i8255_t *p, dpi_lock_t *l, const char *r) {
    if (timer_on) {
        cancel_repeating_timer(&timer);
        timer_on = false;
    }
    ppi = p;
    lock = l;
    strncpy(root, r, sizeof(root) - 1);
    pt = 0;
    job_pending = false;
    cur_dir[0] = 0;
}

// drive A empty: the default image of images.cfg (as the firmware at power on)
void pmd32_mount_default(void) {
    static char def[PATH_MAX_PMD];
    if (!drives[0].path[0] && default_image(def, sizeof(def))) pmd32_mount(0, def, false);
}

void pmd32_print(void) {
    sh_line("folder", "%s%s", sh_path(root), card_away ? ", the SD card is on the PC" : "");
    for (int i = 0; i < PMD32_DRIVES; i++) {
        drive_t *d = &drives[i];
        char label[12];
        snprintf(label, sizeof(label), "drive %c", 'A' + i);
        if (d->path[0]) {
            sh_line(label, "%s, %u tracks x %u sectors%s%s", d->path, d->tracks ? d->tracks : 256, d->sectors,
                    d->wp ? ", write protected" : "", d->open ? "" : ", not open");
        } else {
            sh_line(label, "empty");
        }
    }
    if (errors) sh_line("errors", "%s%lu%s", sh_red(), (unsigned long)errors, sh_off());
    if (sh_detail()) {
        sh_line("commands", "%lu, directory /%s, %lu sectors read, %lu written", (unsigned long)commands, cur_dir,
                (unsigned long)sectors_read, (unsigned long)sectors_written);
        sh_line("SD time", "per sector: read %lu us (max %lu), write %lu us (max %lu)",
                (unsigned long)(sectors_read ? read_us / sectors_read : 0), (unsigned long)read_max_us,
                (unsigned long)(sectors_written ? write_us / sectors_written : 0), (unsigned long)write_max_us);
        sh_line("SD jobs", "%lu, the Z80 waited for the main loop at most %lu us (it allows ~15 s)", (unsigned long)jobs,
                (unsigned long)job_wait_max_us);
        sh_line("timer", "every %u us, longest pass %lu us, %lu passes left to the next tick (8255 locked)",
                TICK_US, (unsigned long)tick_max_us, (unsigned long)ticks_locked);
        job_wait_max_us = tick_max_us = 0;
    }
}

const char *pmd32_result_text(int r) {
    static const char *const names[] = {"OK", "write protected", "format error", "read error", "write error",
                                        "bad drive", "not found", "name too long", "create error",
                                        "no images.cfg", "images.cfg read error", "images.cfg bad",
                                        "unknown image type"};
    return (r >= 0 && r <= PMD32_UI) ? names[r] : "?";
}

void pmd32_list(void) {
    static DIR dir;
    static FILINFO fno;
    if (f_opendir(&dir, root) != FR_OK) {
        printf("no folder %s on the SD card\n", root);
        return;
    }
    while (f_readdir(&dir, &fno) == FR_OK && fno.fname[0]) {
        uint8_t t, s, f;
        if (fno.fattrib & AM_DIR) {
            printf("  [%s]\n", fno.fname);
        } else if (check_image_type(fno.fname, &t, &s, &f) == PMD32_OK) {
            printf("  %-24s %8lu B  %u x %u x 128\n", fno.fname, (unsigned long)fno.fsize, t ? t : 256, s);
        }
    }
    f_closedir(&dir);
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *pmd32_root(void) {
    return root;
}

const char *pmd32_image(int drive) {
    return drive >= 0 && drive < PMD32_DRIVES && drives[drive].open ? drives[drive].path : NULL;
}
