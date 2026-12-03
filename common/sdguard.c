// Which paths of the SD card the network may touch, see sdguard.h

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "sdguard.h"
#include "pmd32.h"
#include "rpd1.h"
#include "ide1.h"
#include "ramdisk.h"
#include "tape.h"
#if defined(DPI_BOARD_DPI1)
#include "fdc.h"
#endif

static const char *const secret_files[] = {"0:/DPI/SECRET.INI", "0:/DPI.INI"};

bool sdg_hidden(const char *dir, const char *name) {
    bool root = !strcmp(dir, "/") || !dir[0];
    return (!strcasecmp(dir, "/DPI") && !strcasecmp(name, "SECRET.INI")) || (root && !strcasecmp(name, "DPI.INI"));
}

bool sdg_temp_name(const char *name) {
    size_t n = strlen(name), l = strlen(SDG_FTP_TMP);
    return !strcasecmp(name, SDG_UPLOAD_TMP) || !strcasecmp(name, SDG_COPY_TMP) ||
           (n == l + 5 && !strncasecmp(name, SDG_FTP_TMP, l) && !strcasecmp(name + l + 1, ".TMP"));
}

bool sdg_clean_path(const char *in, char *out, size_t size) {
    size_t n = strlen(in);
    if (in[0] != '/' || n >= size || n > SDG_PATH_MAX) return false;
    if (n == 1) {
        strcpy(out, "/");
        return true;
    }
    for (const char *p = in + 1;; p++) {
        const char *e = strchr(p, '/');
        size_t l = e ? (size_t)(e - p) : strlen(p);
        if (!l || (l == 1 && p[0] == '.') || (l == 2 && p[0] == '.' && p[1] == '.') || p[l - 1] == '.' || p[l - 1] == ' ') {
            return false;
        }
        for (size_t i = 0; i < l; i++) {
            if ((unsigned char)p[i] < 0x20 || strchr("\\:*?\"<>|", p[i])) return false;
        }
        if (!e) break;
        p = e;
    }
    strcpy(out, in);
    return true;
}

bool sdg_secret_file(FIL *f) {
    static FIL h;
    for (size_t i = 0; i < sizeof(secret_files) / sizeof(secret_files[0]); i++) {
        if (f_open(&h, secret_files[i], FA_READ) != FR_OK) continue;
        bool same = h.dir_sect == f->dir_sect && h.dir_ptr - h.obj.fs->win == f->dir_ptr - f->obj.fs->win;
        f_close(&h);
        if (same) return true;
    }
    return false;
}

// an open image: its path ("0:/A/B.IMG"), the file of its card, what the card keeps in RAM besides the file
enum { KEEPS_NOTHING, KEEPS_RAMDISK, KEEPS_RPD1 };
typedef struct {
    const char *path;
    FIL *fil;
    uint8_t keeps;
} image_t;

// the open images; PMD32 keeps the paths relative to its folder (2026-11-18: the folder /PMD32 could be renamed
// under its open diskettes)
static int images_of(image_t *out, int max) {
    static char pmd[4][100];
    for (int i = 0; i < 4; i++) {
        const char *r = pmd32_image(i);
        pmd[i][0] = 0;
        if (r && r[0]) snprintf(pmd[i], sizeof(pmd[i]), "%s/%s", pmd32_root(), r);
    }
    const image_t all[] = {
        {pmd[0], pmd32_image_file(0), 0}, {pmd[1], pmd32_image_file(1), 0},
        {pmd[2], pmd32_image_file(2), 0}, {pmd[3], pmd32_image_file(3), 0},
        {rpd1_image(0), rpd1_image_file(0), KEEPS_RPD1}, {rpd1_image(1), rpd1_image_file(1), KEEPS_RPD1},
        {ide1_image(0), ide1_image_file(0), 0}, {ide1_image(1), ide1_image_file(1), 0},
        {ramdisk_image(0), ramdisk_image_file(0), KEEPS_RAMDISK}, {ramdisk_image(1), ramdisk_image_file(1), KEEPS_RAMDISK},
        {ramdisk_image(2), ramdisk_image_file(2), KEEPS_RAMDISK}, {ramdisk_image(3), ramdisk_image_file(3), KEEPS_RAMDISK},
        {tape_image(), tape_image_file(), 0},
#if defined(DPI_BOARD_DPI1)
        {fdc_image(0), fdc_image_file(0), 0}, {fdc_image(1), fdc_image_file(1), 0},
        {fdc_image(2), fdc_image_file(2), 0}, {fdc_image(3), fdc_image_file(3), 0},
#endif
    };
    int n = 0;
    for (size_t i = 0; i < sizeof(all) / sizeof(all[0]) && n < max; i++) {
        if (all[i].path && all[i].path[0]) out[n++] = all[i];
    }
    return n;
}

static int images(const char **out, int max) {
    image_t im[20];
    int n = images_of(im, max < 20 ? max : 20);
    for (int i = 0; i < n; i++) out[i] = im[i].path;
    return n;
}

int sdg_open_images(const char **names, int max) {
    int n = images(names, max);
    for (int i = 0; i < n; i++) {
        const char *b = strrchr(names[i], '/');
        if (!b) b = strrchr(names[i], ':');
        if (b) names[i] = b + 1;
    }
    return n;
}

static const char *bare(const char *p) {           // without "0:" and the leading slashes
    if (p[0] && p[1] == ':') p += 2;
    while (*p == '/') p++;
    return p;
}

// The image fpath ("0:/A/B") as one the cards have open, NULL = none
static const image_t *open_image(const char *fpath) {
    static image_t im[20];
    int n = images_of(im, 20);
    for (int i = 0; i < n; i++) {
        if (im[i].fil && !strcasecmp(bare(im[i].path), bare(fpath))) return &im[i];
    }
    return NULL;
}

FRESULT sdg_open_read(FIL *f, const char *fpath, bool *borrowed) {
    *borrowed = false;
    FRESULT fr = f_open(f, fpath, FA_READ);
    if (fr != FR_LOCKED) return fr;
    const image_t *im = open_image(fpath);
    if (!im) return FR_LOCKED;
    if (im->keeps == KEEPS_RAMDISK) ramdisk_flush();
    if (im->keeps == KEEPS_RPD1) rpd1_flush();
    fr = f_sync(im->fil);               // its last sector out of the buffer of the card
    if (fr != FR_OK) return fr;
    memcpy(f, im->fil, sizeof(*f));
    fr = f_lseek(f, 0);
    if (fr == FR_OK) *borrowed = true;
    return fr;
}

bool sdg_still_open(const char *fpath) {
    return open_image(fpath) != NULL;
}

void sdg_close_read(FIL *f, bool borrowed) {
    if (!borrowed) f_close(f);
}

bool sdg_image_under(const char *dir) {
    const char *imgs[20];
    int n = images(imgs, 20);
    const char *d = bare(dir);
    size_t l = strlen(d);
    for (int i = 0; i < n; i++) {
        const char *p = bare(imgs[i]);
        if (!l || (!strncasecmp(p, d, l) && p[l] == '/')) return true;      // the root holds them all
    }
    return false;
}
