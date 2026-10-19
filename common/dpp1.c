// DPP-1, see dpp1.h. Ports of the card: devio handlers on core 1, every 8255 access under the lock it shares with
// the PMD32-SD on core 0. Up to CARD_MAX pieces (2026-10-19): each its own state from the RAM pool (pool.h).

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "i8255.h"
#include "config.h"
#include "cards.h"
#include "pool.h"
#include "dpp1.h"
#include "shell.h"

typedef struct {
    i8255_t ppi[2];
    dpi_lock_t lock;
    uint8_t base;
    int pmd_channel;                    // 1, 2, 0 = none
    char name[12], tag[24];
} dpp_t;

static dpp_t *dpp[CARD_MAX];
static int n_dpp;

// the piece of a port (core 1): the second only when the port is among its 8
static __force_inline dpp_t *of_port(uint8_t port) {
    return n_dpp > 1 && (uint8_t)(port - dpp[1]->base) < 8 ? dpp[1] : dpp[0];
}

static uint8_t __not_in_flash_func(dpp_read)(uint8_t port) {
    dpp_t *d = of_port(port);
    dpi_lock(&d->lock);
    uint8_t v = i8255_read(&d->ppi[(port >> 2) & 1], port & 3);
    dpi_unlock(&d->lock);
    return v;
}

static void __not_in_flash_func(dpp_write)(uint8_t port, uint8_t data) {
    dpp_t *d = of_port(port);
    dpi_lock(&d->lock);
    i8255_write(&d->ppi[(port >> 2) & 1], port & 3, data);
    dpi_unlock(&d->lock);
}

void dpp1_reset(void) {
    for (int i = 0; i < n_dpp; i++) {
        dpp_t *d = dpp[i];
        dpi_lock(&d->lock);
        i8255_reset(&d->ppi[0]);
        i8255_reset(&d->ppi[1]);
        dpi_unlock(&d->lock);
    }
}

// over a restart of the DPI (warm.h): warm.c calls without a piece, so a pair of functions per piece
static void keep_save_d(dpp_t *d, void *buf) {
    i8255_kept_t *k = buf;
    dpi_lock(&d->lock);
    i8255_save(&d->ppi[0], &k[0]);
    i8255_save(&d->ppi[1], &k[1]);
    dpi_unlock(&d->lock);
}

static void keep_restore_d(dpp_t *d, const void *buf) {
    const i8255_kept_t *k = buf;
    i8255_restore(&d->ppi[0], &k[0]);
    i8255_restore(&d->ppi[1], &k[1]);
}

static void keep_save_0(void *buf) { keep_save_d(dpp[0], buf); }
static void keep_save_1(void *buf) { keep_save_d(dpp[1], buf); }
static void keep_restore_0(const void *buf) { keep_restore_d(dpp[0], buf); }
static void keep_restore_1(const void *buf) { keep_restore_d(dpp[1], buf); }

bool dpp1_init(const char *section, int n) {
    static char v[40];
    uint32_t b;
    if (!config_get(section, "type", v, sizeof(v)) || n_dpp >= CARD_MAX) return false;
    if (strcasecmp(v, "DPP-1") != 0) {
        config_problem("DPI.INI [%s] type=%s: only DPP-1 here, card off", section, v);
        return false;
    }
    dpp_t *d = pool_take("DPP-1", sizeof(dpp_t));
    if (!d) {
        config_problem("DPP-1: no RAM in the pool ('mem'), card off");
        return false;
    }
    d->base = 0x28;
    d->pmd_channel = n ? 0 : 2;         // the PMD32-SD is one unit: on the first piece unless DPI.INI says so
    if (n) snprintf(d->name, sizeof(d->name), "DPP-1 #%d", n + 1);
    else snprintf(d->name, sizeof(d->name), "DPP-1");
    if (config_get(section, "base", v, sizeof(v))) {
        if (config_num(v, 0x38, &b) && (b & 7) == 0) d->base = (uint8_t)b;
        else config_problem("DPI.INI [%s] base=%s: 00h-38h in steps of 8 (switch S1), 28h kept", section, v);
    }
    if (config_get(section, "pmd_channel", v, sizeof(v))) {
        if (v[0] >= '0' && v[0] <= '2' && !v[1]) d->pmd_channel = v[0] - '0';
        else config_problem("DPI.INI [%s] pmd_channel=%s: 0, 1 or 2; %d kept", section, v, d->pmd_channel);
    }
    if (n_dpp && d->base == dpp[0]->base) {
        config_problem("DPI.INI [%s] base=%02Xh: the first DPP-1 is there, card off", section, d->base);
        return false;
    }
    i8255_init(&d->ppi[0]);
    i8255_init(&d->ppi[1]);
    snprintf(d->tag, sizeof(d->tag), "DPP-1 %02Xh 8255", d->base);
    warm_keep(d->tag, 2 * sizeof(i8255_kept_t), n_dpp ? keep_save_1 : keep_save_0,
              n_dpp ? keep_restore_1 : keep_restore_0);
    dpp[n_dpp++] = d;
    if (d->pmd_channel) {
        char where[24];
        snprintf(where, sizeof(where), "DPP-1 %02Xh", d->base + 4 * (d->pmd_channel - 1));
        if (!pmd32_connect(&d->ppi[d->pmd_channel - 1], &d->lock, where)) d->pmd_channel = 0;
    }
    devio_map(d->base, (uint8_t)(d->base + 7), dpp_read, dpp_write, DEVIO_WRITE_WAIT);
    config_log("%s on %02Xh-%02Xh%s", d->name, d->base, d->base + 7, d->pmd_channel ? ", PMD32-SD connected" : "");
    return true;
}

void dpp1_print(void) {
    for (int i = 0; i < n_dpp; i++) {
        dpp_t *d = dpp[i];
        sh_head(d->name, "%02Xh-%02Xh", d->base, d->base + 7);
        i8255_t c[2];
        dpi_lock(&d->lock);
        c[0] = d->ppi[0];
        c[1] = d->ppi[1];
        dpi_unlock(&d->lock);
        for (int ch = 0; ch < 2; ch++) {
            char label[12];
            snprintf(label, sizeof(label), "channel %d", ch + 1);
            if (d->pmd_channel == ch + 1) sh_line(label, "PMD32-SD (%02Xh)", d->base + 4 * ch);
            else sh_line(label, "free");
        }
        if (sh_detail()) {
            sh_line("8255", "channel 1 CW %02X, channel 2 CW %02X", c[0].ctrl, c[1].ctrl);
            if (d->pmd_channel) {
                i8255_t p = c[d->pmd_channel - 1];
                sh_line("PMD32-SD", "/OBF %d IBF %d INTE1 %d INTE2 %d", !p.obf_a, p.ibf_a, p.inte1, p.inte2);
            }
        }
    }
}
