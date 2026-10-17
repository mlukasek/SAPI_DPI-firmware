// The cassette recorder of the DSM-1, see tape.h. The .DTP format is described in tools/tape.py.

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "config.h"
#include "tape.h"
#include "sdhealth.h"
#include "shell.h"

#define HDR 8                           // "DPITAPE\x01"
#define REC_MAX 1024                    // a longer recording block goes out in parts (gap 0 = back to back)

static FIL f;
static bool open_, loaded, wp, card_away;
static char path_[64];

// tape time (us): the position of the tape under the head
static uint64_t pos;

// playing
static FSIZE_t next_off;                // the next block header in the file
static bool in_block;
static FSIZE_t block_off;               // header of the current block (a recording starts there)
static uint64_t block_start, prev_end;  // tape time of the first byte of the block, the end of the previous block
static uint64_t before_block;           // prev_end before the current block
static uint16_t block_n, block_i;
static uint8_t block_fb;

// recording
static bool recording;
static uint8_t rec[REC_MAX];
static uint16_t rec_n;
static uint8_t rec_fb;
static uint64_t rec_start, rec_end;     // tape time of the block's first byte, the end of its last byte
static uint64_t last_end;               // the end of the last block on the tape

static uint32_t played, recorded;

static uint32_t char_us(uint8_t fb) {
    return (uint32_t)((fb * 1000000u + TAPE_BAUD / 2) / TAPE_BAUD);
}

static void rewind_state(void) {
    pos = 0;
    next_off = HDR;
    in_block = false;
    prev_end = 0;
    recording = false;
    rec_n = 0;
}

static bool open_file(void) {
    if (f_open(&f, path_, wp ? FA_READ : (FA_READ | FA_WRITE)) != FR_OK) return false;
    sd_health_track(&f);
    char magic[HDR];
    UINT br;
    if (f_read(&f, magic, HDR, &br) != FR_OK || br != HDR || memcmp(magic, "DPITAPE\x01", HDR)) {
        f_close(&f);
        return false;
    }
    open_ = true;
    return true;
}

bool tape_load(const char *p, bool w) {
    tape_eject();
    snprintf(path_, sizeof(path_), "0:/%s", p[0] == '/' ? p + 1 : p);
    wp = w;
    if (!open_file()) {
        wp = true;                      // a read-only file?
        if (!open_file()) {
            config_problem("tape: %s is not a DPI tape (.DTP)", path_);
            return false;
        }
    }
    loaded = true;
    rewind_state();
    config_log("tape: %s inserted%s", path_, wp ? " (write protected)" : "");
    return true;
}

bool tape_new(const char *p) {
    tape_eject();
    snprintf(path_, sizeof(path_), "0:/%s", p[0] == '/' ? p + 1 : p);
    FRESULT fr = f_open(&f, path_, FA_WRITE | FA_CREATE_NEW);
    if (fr == FR_NO_PATH) {             // the folder (e.g. /TAPE) first
        char dir[64];
        strcpy(dir, path_);
        char *sl = strrchr(dir, '/');
        if (sl) *sl = 0;
        f_mkdir(dir);
        fr = f_open(&f, path_, FA_WRITE | FA_CREATE_NEW);
    }
    if (fr != FR_OK) {
        config_problem("tape: %s cannot be created (FatFs %d)", path_, fr);
        return false;
    }
    UINT bw;
    f_write(&f, "DPITAPE\x01", HDR, &bw);
    f_close(&f);
    return tape_load(p, false);
}

static void flush_rec(void) {
    if (!rec_n || !open_) {
        rec_n = 0;
        return;
    }
    uint8_t h[7];
    uint32_t gap = (uint32_t)(rec_start - last_end);
    h[0] = (uint8_t)gap; h[1] = (uint8_t)(gap >> 8); h[2] = (uint8_t)(gap >> 16); h[3] = (uint8_t)(gap >> 24);
    h[4] = (uint8_t)rec_n; h[5] = (uint8_t)(rec_n >> 8);
    h[6] = rec_fb;
    UINT bw;
    f_write(&f, h, 7, &bw);
    f_write(&f, rec, rec_n, &bw);
    f_sync(&f);
    last_end = rec_end;
    rec_n = 0;
}

void tape_stop(void) {
    if (recording) {
        flush_rec();
        recording = false;
        next_off = f_tell(&f);          // playing goes on after the recording
        in_block = false;
        prev_end = last_end;
    }
}

void tape_eject(void) {
    tape_stop();
    if (open_) f_close(&f);
    open_ = loaded = false;
}

void tape_rewind(void) {
    tape_stop();
    rewind_state();
}

void tape_set_wp(bool w) {
    if (!loaded) return;
    tape_stop();
    FSIZE_t keep = next_off;
    f_close(&f);
    open_ = false;
    wp = w;
    if (!open_file() && (wp = true, !open_file())) {
        loaded = false;
        return;
    }
    next_off = keep;
}

bool tape_loaded(void) { return loaded; }
bool tape_wp(void) { return wp; }

// ---- playing ----

static bool read_header(void) {
    uint8_t h[7];
    UINT br;
    if (f_lseek(&f, next_off) != FR_OK || f_read(&f, h, 7, &br) != FR_OK || br != 7) return false;
    uint32_t gap = (uint32_t)h[0] | (uint32_t)h[1] << 8 | (uint32_t)h[2] << 16 | (uint32_t)h[3] << 24;
    block_off = next_off;
    block_n = (uint16_t)(h[4] | h[5] << 8);
    block_fb = h[6] ? h[6] : 11;
    before_block = prev_end;
    block_start = prev_end + gap;
    block_i = 0;
    next_off += 7 + block_n;
    in_block = block_n > 0;
    if (!in_block) prev_end = block_start;
    return true;
}

void tape_play(uint32_t us, void (*deliver)(uint8_t b)) {
    if (!loaded || card_away) return;
    tape_stop();
    pos += us;
    for (;;) {
        if (!in_block && !read_header()) return;            // the end of the tape: the motor runs, nothing comes
        if (!in_block) continue;
        uint32_t cu = char_us(block_fb);
        uint64_t end = block_start + (uint64_t)(block_i + 1) * cu;
        if (end > pos) return;
        uint8_t b;
        UINT br;
        if (f_lseek(&f, block_off + 7 + block_i) != FR_OK || f_read(&f, &b, 1, &br) != FR_OK || br != 1) return;
        deliver(b);
        played++;
        if (++block_i >= block_n) {
            in_block = false;
            prev_end = block_start + (uint64_t)block_n * cu;
        }
    }
}

// ---- recording ----

static void start_recording(void) {
    // from here on the tape is overwritten: cut the file at the block under the head (or the next one)
    FSIZE_t cut = in_block ? block_off : next_off;
    last_end = in_block ? before_block : prev_end;
    if (f_lseek(&f, cut) == FR_OK) f_truncate(&f);
    in_block = false;
    rec_n = 0;
    recording = true;
}

void tape_record_advance(uint32_t us) {
    if (!loaded || wp || card_away) return;
    if (!recording) start_recording();
    pos += us;
}

void tape_record_char(uint8_t b, uint8_t fb) {
    if (!loaded || wp || card_away) return;
    if (!recording) start_recording();
    uint32_t cu = char_us(fb);
    if (rec_n && (pos < rec_end + cu / 2) && fb == rec_fb && rec_n < REC_MAX) {
        rec[rec_n++] = b;               // back to back: the same block, on the bit grid of the block
        rec_end += cu;
    } else {
        if (rec_n) flush_rec();
        rec_start = pos < last_end ? last_end : pos;    // never before the end of the last block
        rec_fb = fb;
        rec[0] = b;
        rec_n = 1;
        rec_end = rec_start + cu;
    }
    recorded++;
}

// ---- SD card lent to the PC ----

void tape_sd_leaving(void) {
    tape_stop();
    card_away = true;
    if (open_) {
        f_close(&f);
        open_ = false;
    }
}

void tape_sd_back(void) {
    card_away = false;
    if (loaded && !open_file()) {
        loaded = false;
        config_problem("tape: %s cannot be opened again", path_);
    }
}

void tape_print(void) {
    if (!loaded) {
        sh_line("tape", "none");
        return;
    }
    sh_line("tape", "%s%s, at %lu.%lu s%s", sh_path(path_), wp ? ", write protected" : "",
            (unsigned long)(pos / 1000000), (unsigned long)(pos / 100000 % 10), recording ? ", recording" : "");
    if (sh_detail()) sh_line("bytes", "%lu played, %lu recorded", (unsigned long)played, (unsigned long)recorded);
}

// the image open in it (as given when mounted), NULL = none; the web marks it "in use" (firmware/web_api.c)
const char *tape_image(void) {
    return open_ ? path_ : NULL;
}
