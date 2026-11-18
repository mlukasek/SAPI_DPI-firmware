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

// the paths of the open images ("0:/A/B.IMG"); PMD32 keeps them relative to its folder (2026-11-18: the folder
// /PMD32 could be renamed under its open diskettes)
static int images(const char **out, int max) {
    static char pmd[4][100];
    for (int i = 0; i < 4; i++) {
        const char *r = pmd32_image(i);
        pmd[i][0] = 0;
        if (r && r[0]) snprintf(pmd[i], sizeof(pmd[i]), "%s/%s", pmd32_root(), r);
    }
    const char *p[] = {pmd[0], pmd[1], pmd[2], pmd[3], rpd1_image(0), rpd1_image(1),
                       ide1_image(0), ide1_image(1), ramdisk_image(0), ramdisk_image(1),
                       ramdisk_image(2), ramdisk_image(3), tape_image(),
#if defined(DPI_BOARD_DPI1)
                       fdc_image(0), fdc_image(1), fdc_image(2), fdc_image(3),
#endif
                       };
    int n = 0;
    for (size_t i = 0; i < sizeof(p) / sizeof(p[0]) && n < max; i++) {
        if (p[i] && p[i][0]) out[n++] = p[i];
    }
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
