// Copying a file or a folder on the SD card in the background, see filecopy.h

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "filecopy.h"
#include "sdguard.h"
#include "pool.h"
#include "config.h"
#include "usb.h"
#include "web.h"

#define STEP  2048u                     // bytes per step, as an upload (web.c upload_poll)
#define DEPTH 8                         // folders in folders

typedef struct {                        // lent from the pool while the copy runs (3.2 KB of a 4 KB page)
    FIL in, out;
    uint8_t buf[STEP];
} work_t;

static work_t *w;
static uint8_t state = FILECOPY_IDLE;
static bool folder, overwrite, in_open, out_open, in_borrowed;   // borrowed: an image in use (sdg_open_read)
static const char *err;
static char root_src[100], root_dst[100];   // "0:/A", "0:/B" as asked
static char rel[160];                   // the folder below the roots: "" or "/X/Y"
static uint16_t at[DEPTH + 1];          // entries already taken in each level of folders
static int depth;
static char src[200], dst[200], tmp[200];
static uint32_t files, bytes, file_bytes, file_size, crc, crc_back, t0, took;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static void close_files(void) {
    if (in_open) sdg_close_read(&w->in, in_borrowed);
    if (out_open) f_close(&w->out);
    in_open = out_open = false;
}

static void end(uint8_t st, const char *why) {
    if (w) {
        close_files();
        pool_return(w);
        w = NULL;
    }
    if (st == FILECOPY_ERROR && tmp[0]) f_unlink(tmp);  // never half a file under the right name
    tmp[0] = 0;
    took = now_ms() - t0;
    state = st;
    err = why;
    if (st == FILECOPY_DONE) {
        config_log("web: %s copied to %s (%lu %s, %lu KB in %lu s)", root_src + 2, root_dst + 2, (unsigned long)files,
                   files == 1 ? "file" : "files", (unsigned long)(bytes / 1024u), (unsigned long)((took + 500u) / 1000u));
    } else {
        config_log("web: copy of %s to %s stopped: %s (%s)", root_src + 2, root_dst + 2, why, src[0] ? src + 2 : "");
    }
}

static const char *fr_text(FRESULT fr) {
    switch (fr) {
    case FR_LOCKED: return "in use: an emulated card has it open (eject it first)";
    case FR_EXIST: return "exists";
    case FR_DENIED: return "the SD card is full";
    case FR_NO_FILE: return "no such file";
    case FR_NO_PATH: return "no such folder";
    default: return "the SD card failed";
    }
}

// src and dst are set: the copy of one file begins
static void file_begin(void) {
    const char *slash = strrchr(dst, '/');
    snprintf(tmp, sizeof(tmp), "%.*s/" SDG_COPY_TMP, (int)(slash - dst), dst);
    FRESULT fr = sdg_open_read(&w->in, src, &in_borrowed);    // an image in use: through its card (2026-12-03)
    if (fr) {
        end(FILECOPY_ERROR, fr_text(fr));
        return;
    }
    in_open = true;
    fr = f_open(&w->out, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr) {
        tmp[0] = 0;
        end(FILECOPY_ERROR, fr_text(fr));
        return;
    }
    out_open = true;
    file_size = (uint32_t)f_size(&w->in);
    file_bytes = 0;
    crc = 0;
    state = FILECOPY_COPY;
}

static void step_copy(void) {
    UINT br, bw;
    if (in_borrowed && !sdg_still_open(src)) {
        end(FILECOPY_ERROR, "the image was ejected meanwhile");
        return;
    }
    FRESULT fr = f_read(&w->in, w->buf, STEP, &br);
    if (fr) {
        end(FILECOPY_ERROR, "the SD card failed (read)");
        return;
    }
    if (br) {
        crc = web_crc32(crc, w->buf, br);
        fr = f_write(&w->out, w->buf, br, &bw);
        if (fr || bw < br) {
            end(FILECOPY_ERROR, fr ? "the SD card failed (write)" : "the SD card is full");
            return;
        }
        file_bytes += br;
        bytes += br;
        return;
    }
    sdg_close_read(&w->in, in_borrowed);
    in_open = false;
    fr = f_close(&w->out);              // the rest of the data and the directory entry go to the card
    out_open = false;
    if (!fr) fr = f_open(&w->out, tmp, FA_READ);
    if (fr) {
        end(FILECOPY_ERROR, "the SD card failed (write)");
        return;
    }
    out_open = true;
    crc_back = 0;
    state = FILECOPY_VERIFY;
}

static void step_verify(void) {
    UINT br;
    FRESULT fr = f_read(&w->out, w->buf, STEP, &br);
    if (fr) {
        end(FILECOPY_ERROR, "the SD card failed (read back)");
        return;
    }
    if (br) {
        crc_back = web_crc32(crc_back, w->buf, br);
        return;
    }
    f_close(&w->out);
    out_open = false;
    if (crc_back != crc) {
        end(FILECOPY_ERROR, "the copy reads back different (CRC32)");
        return;
    }
    if (overwrite) {                    // only a single file may replace one (filecopy_start)
        fr = f_unlink(dst);
        if (fr && fr != FR_NO_FILE) {
            end(FILECOPY_ERROR, fr_text(fr));
            return;
        }
    }
    fr = f_rename(tmp, dst);
    if (fr) {
        end(FILECOPY_ERROR, fr_text(fr));
        return;
    }
    tmp[0] = 0;
    files++;
    if (folder) state = FILECOPY_SCAN;
    else end(FILECOPY_DONE, NULL);
}

// the next entry of the folder rel: one directory open at a time and only for this step (FatFs counts open
// directories with the open files, FF_FS_LOCK); the entries already done are read past again
static void step_scan(void) {
    static DIR d;
    static FILINFO fi;
    snprintf(src, sizeof(src), "%s%s", root_src, rel);
    FRESULT fr = f_opendir(&d, src);
    bool got = false;
    if (!fr) {
        for (uint16_t skip = at[depth]; (fr = f_readdir(&d, &fi)) == FR_OK && fi.fname[0];) {
            if (skip) {
                skip--;
                continue;
            }
            got = true;
            break;
        }
        f_closedir(&d);
    }
    if (fr) {
        end(FILECOPY_ERROR, fr_text(fr));
        return;
    }
    if (!got) {                         // this folder is done
        if (!depth) {
            end(FILECOPY_DONE, NULL);
            return;
        }
        *strrchr(rel, '/') = 0;
        depth--;
        return;
    }
    at[depth]++;
    const char *dir = src + 2;          // "/A/X" for the rules of sdguard
    if (fi.fattrib & (AM_HID | AM_SYS) || sdg_hidden(dir[0] ? dir : "/", fi.fname) || sdg_temp_name(fi.fname)) return;
    size_t l = strlen(rel);
    if (l + 1 + strlen(fi.fname) >= sizeof(rel) || strlen(root_src) + l + strlen(fi.fname) + 2 >= sizeof(src) - 16 ||
        strlen(root_dst) + l + strlen(fi.fname) + 2 >= sizeof(dst) - 16) {
        end(FILECOPY_ERROR, "a path is too long");
        return;
    }
    if (fi.fattrib & AM_DIR) {
        if (depth >= DEPTH) {
            end(FILECOPY_ERROR, "folders in folders too deep (more than 8)");
            return;
        }
        snprintf(rel + l, sizeof(rel) - l, "/%s", fi.fname);
        snprintf(dst, sizeof(dst), "%s%s", root_dst, rel);
        fr = f_mkdir(dst);
        if (fr) {
            end(FILECOPY_ERROR, fr_text(fr));
            return;
        }
        at[++depth] = 0;
        return;
    }
    snprintf(src, sizeof(src), "%s%s/%s", root_src, rel, fi.fname);
    snprintf(dst, sizeof(dst), "%s%s/%s", root_dst, rel, fi.fname);
    file_begin();
}

bool filecopy_busy(void) {
    return state == FILECOPY_SCAN || state == FILECOPY_COPY || state == FILECOPY_VERIFY;
}

int filecopy_start(const char *from, const char *to, bool over, const char **msg) {
    *msg = "a copy is running";
    if (filecopy_busy()) return 503;
    size_t lf = strlen(from);
    *msg = "the copy would go onto or into itself";
    if (!strncasecmp(to, from, lf) && (to[lf] == '/' || !to[lf])) return 400;
    *msg = "bad path";
    if (lf >= sizeof(root_src) || strlen(to) >= sizeof(root_dst) || !strcmp(from, "0:/")) return 400;
    static FILINFO fi;
    FRESULT fr = f_stat(from, &fi);
    if (fr) {
        *msg = fr_text(fr);
        return 404;
    }
    bool is_dir = fi.fattrib & AM_DIR;
    fr = f_stat(to, &fi);
    if (fr == FR_OK && (is_dir || (fi.fattrib & AM_DIR) || !over)) {
        *msg = "exists";
        return 409;
    }
    if (fr == FR_NO_PATH) {
        *msg = "no such folder";
        return 404;
    }
    w = pool_lend("copy", sizeof(work_t));
    *msg = "no memory for a copy just now (the RAM disk is busy), try again";
    if (!w) return 503;
    snprintf(root_src, sizeof(root_src), "%s", from);
    snprintf(root_dst, sizeof(root_dst), "%s", to);
    folder = is_dir;
    overwrite = over && !is_dir;
    in_open = out_open = false;
    files = bytes = file_bytes = file_size = 0;
    err = NULL;
    tmp[0] = 0;
    t0 = now_ms();
    if (folder) {
        fr = f_mkdir(root_dst);
        if (fr) {
            pool_return(w);
            w = NULL;
            *msg = fr_text(fr);
            return fr == FR_EXIST ? 409 : 500;
        }
        rel[0] = 0;
        depth = 0;
        at[0] = 0;
        src[0] = 0;
        state = FILECOPY_SCAN;
        return 0;
    }
    snprintf(src, sizeof(src), "%s", from);
    snprintf(dst, sizeof(dst), "%s", to);
    file_begin();
    if (state == FILECOPY_ERROR) {
        *msg = err;
        return 409;
    }
    return 0;
}

void filecopy_poll(void) {
    if (!filecopy_busy()) return;
    if (usb_disk_state() == USB_DISK_PC) {      // filecopy_sd_leaving was first; only if it came another way
        end(FILECOPY_ERROR, "the SD card went to the PC");
        return;
    }
    if (state == FILECOPY_SCAN) step_scan();
    else if (state == FILECOPY_COPY) step_copy();
    else step_verify();
}

void filecopy_stop(void) {
    if (filecopy_busy()) end(FILECOPY_ERROR, "stopped");
}

void filecopy_sd_leaving(void) {
    if (filecopy_busy()) end(FILECOPY_ERROR, "the SD card went to the PC");
}

void filecopy_info(filecopy_info_t *i) {
    i->state = state;
    i->error = err;
    i->from = root_src[0] ? root_src + 2 : "";
    i->to = root_dst[0] ? root_dst + 2 : "";
    i->now = src[0] ? src + 2 : "";
    i->files = files;
    i->bytes = bytes;
    i->file_bytes = file_bytes;
    i->file_size = file_size;
    i->ms = filecopy_busy() ? now_ms() - t0 : took;
}
