// IDE-1, see ide1.h. Port C of the IDE 8255 drives the IDE control lines through 7406/7407 (a 1 asserts the
// active low signal): PC0-2 DA0-2, PC3 /CS1FX, PC4 /CS3FX, PC5 /DIOW, PC6 /DIOR, PC7 /RESET. As in SAPIemu
// (src/cards/ide1.cpp): a register is read at the rising edge of PC6 (the Z80 then reads PB = D8-15 and PA = D0-7),
// written at the falling edge of PC5 from the PA/PB output latches; PC7 rising resets the disk. The lines count
// only while port C is an output (CW 80h or 92h). Up to CARD_MAX pieces (2026-10-19), each from the RAM pool.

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
#include "ide_disk.h"
#include "ide1.h"
#include "shell.h"

enum { PC_CS1 = 0x08, PC_CS3 = 0x10, PC_DIOW = 0x20, PC_DIOR = 0x40, PC_RESET = 0x80 };

typedef struct {
    i8255_t ppi_ide, ppi_pmd;
    dpi_lock_t lock;
    uint8_t ide_base, pmd_base;
    bool disk, pmd;
    uint8_t last_pc;
    uint32_t strobes;
    char name[12], tag[24];
    ide_disk_t d;
} ide_t;

static ide_t *ide[CARD_MAX];
static int n_ide;

// the piece of a port (core 1): the second only when the port is among its 4
static __force_inline ide_t *of_ide(uint8_t port) {
    return n_ide > 1 && (uint8_t)(port - ide[1]->ide_base) < 4 ? ide[1] : ide[0];
}

static __force_inline ide_t *of_pmd(uint8_t port) {
    return n_ide > 1 && (uint8_t)(port - ide[1]->pmd_base) < 4 ? ide[1] : ide[0];
}

// port C changed (lock held): the IDE signals
static void __not_in_flash_func(pc_changed)(ide_t *c) {
    uint8_t pc = (c->ppi_ide.ctrl & 0x09) == 0 ? c->ppi_ide.out_c : 0;
    uint8_t rising = (uint8_t)(pc & ~c->last_pc), falling = (uint8_t)(c->last_pc & ~pc);
    if (rising & PC_RESET) ide_disk_reset(&c->d);
    bool cs1 = (pc & PC_CS1) != 0, cs3 = (pc & PC_CS3) != 0;
    if ((rising & PC_DIOR) && (cs1 || cs3)) {
        int reg = pc & 7;
        uint16_t w = ide_disk_read_reg(&c->d, cs1, reg);
        c->ppi_ide.pins_a = (uint8_t)w;
        c->ppi_ide.pins_b = (reg == 0 && cs1) ? (uint8_t)(w >> 8) : 0xFF;     // 8-bit registers: D8-D15 float
        c->strobes++;
    }
    bool cs1w = (c->last_pc & PC_CS1) != 0, cs3w = (c->last_pc & PC_CS3) != 0;
    if ((falling & PC_DIOW) && (cs1w || cs3w)) {                            // the disk latches at the end of /DIOW
        ide_disk_write_reg(&c->d, cs1w, c->last_pc & 7, (uint16_t)(c->ppi_ide.out_a | (c->ppi_ide.out_b << 8)));
        c->strobes++;
    }
    c->last_pc = pc;
}

static uint8_t __not_in_flash_func(ide_read)(uint8_t port) {
    ide_t *c = of_ide(port);
    dpi_lock(&c->lock);
    uint8_t v = i8255_read(&c->ppi_ide, port & 3);
    dpi_unlock(&c->lock);
    return v;
}

static void __not_in_flash_func(ide_write)(uint8_t port, uint8_t data) {
    ide_t *c = of_ide(port);
    dpi_lock(&c->lock);
    i8255_write(&c->ppi_ide, port & 3, data);
    if ((port & 3) >= 2) pc_changed(c);     // port C, or the control word (mode set clears port C, bit set/reset)
    dpi_unlock(&c->lock);
}

static uint8_t __not_in_flash_func(pmd_read)(uint8_t port) {
    ide_t *c = of_pmd(port);
    dpi_lock(&c->lock);
    uint8_t v = i8255_read(&c->ppi_pmd, port & 3);
    dpi_unlock(&c->lock);
    return v;
}

static void __not_in_flash_func(pmd_write)(uint8_t port, uint8_t data) {
    ide_t *c = of_pmd(port);
    dpi_lock(&c->lock);
    i8255_write(&c->ppi_pmd, port & 3, data);
    dpi_unlock(&c->lock);
}

void ide1_reset(void) {
    for (int i = 0; i < n_ide; i++) {
        ide_t *c = ide[i];
        dpi_lock(&c->lock);
        i8255_reset(&c->ppi_ide);
        i8255_reset(&c->ppi_pmd);
        c->ppi_ide.pins_a = c->ppi_ide.pins_b = 0xFF;
        c->last_pc = 0;
        dpi_unlock(&c->lock);
    }
}

static bool yes(const char *v) {
    return v[0] == '1' || !strcasecmp(v, "yes") || !strcasecmp(v, "on") || !strcasecmp(v, "true");
}

// over a restart of the DPI (warm.h): warm.c calls without a piece, so a pair of functions per piece
static void keep_save_c(ide_t *c, void *buf) {
    i8255_kept_t *k = buf;
    dpi_lock(&c->lock);
    i8255_save(&c->ppi_ide, &k[0]);
    i8255_save(&c->ppi_pmd, &k[1]);
    dpi_unlock(&c->lock);
}

static void keep_restore_c(ide_t *c, const void *buf) {
    const i8255_kept_t *k = buf;
    i8255_restore(&c->ppi_ide, &k[0]);
    i8255_restore(&c->ppi_pmd, &k[1]);
}

static void keep_save_0(void *buf) { keep_save_c(ide[0], buf); }
static void keep_save_1(void *buf) { keep_save_c(ide[1], buf); }
static void keep_restore_0(const void *buf) { keep_restore_c(ide[0], buf); }
static void keep_restore_1(const void *buf) { keep_restore_c(ide[1], buf); }

bool ide1_init(const char *section, int n) {
    static char v[64], image[64];
    uint32_t b, create_mb = 128;
    bool ro = false;
    if (!config_get(section, "type", v, sizeof(v)) || n_ide >= CARD_MAX) return false;
    if (strcasecmp(v, "IDE-1") != 0) {
        config_problem("DPI.INI [%s] type=%s: only IDE-1 here, card off", section, v);
        return false;
    }
    ide_t *c = pool_take("IDE-1", sizeof(ide_t));
    if (!c) {
        config_problem("IDE-1: no RAM in the pool ('mem'), card off");
        return false;
    }
    c->ide_base = n ? 0x60 : 0x58;
    c->pmd_base = (uint8_t)(c->ide_base + 4);
    if (n) snprintf(c->name, sizeof(c->name), "IDE-1 #%d", n + 1);
    else snprintf(c->name, sizeof(c->name), "IDE-1");
    if (config_get(section, "ide_base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &b) && (b & 3) == 0) c->ide_base = (uint8_t)b;
        else config_problem("DPI.INI [%s] ide_base=%s: a multiple of 4, %02Xh kept", section, v, c->ide_base);
    }
    if (config_get(section, "pmd_base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &b) && (b & 3) == 0) c->pmd_base = (uint8_t)b;
        else config_problem("DPI.INI [%s] pmd_base=%s: a multiple of 4, %02Xh kept", section, v, c->pmd_base);
    }
    if (n) snprintf(image, sizeof(image), "/IDE/SAPI_HDD%d.IMG", n + 1);
    else snprintf(image, sizeof(image), "/IDE/SAPI_HDD.IMG");
    if (config_get(section, "image", v, sizeof(v))) strcpy(image, v);
    if (config_get(section, "create_mb", v, sizeof(v)) && !config_num(v, 2048, &create_mb)) {
        config_problem("DPI.INI [%s] create_mb=%s: 0-2048, 128 kept", section, v);
        create_mb = 128;
    }
    if (config_get(section, "readonly", v, sizeof(v))) ro = yes(v);
    if (config_get(section, "pmd", v, sizeof(v))) c->pmd = yes(v);
    if (n_ide && (c->ide_base == ide[0]->ide_base || c->pmd_base == ide[0]->pmd_base)) {
        config_problem("DPI.INI [%s]: the ports of the first IDE-1, card off", section);
        return false;
    }

    i8255_init(&c->ppi_ide);
    i8255_init(&c->ppi_pmd);
    snprintf(c->tag, sizeof(c->tag), "IDE-1 %02Xh %02Xh 8255", c->ide_base, c->pmd_base);
    warm_keep(c->tag, 2 * sizeof(i8255_kept_t), n_ide ? keep_save_1 : keep_save_0,
              n_ide ? keep_restore_1 : keep_restore_0);
    ide_disk_init(&c->d, &c->lock);
    c->disk = image[0] && ide_disk_open(&c->d, image, ro, create_mb);
    ide[n_ide++] = c;
    if (c->pmd) {
        char where[24];
        snprintf(where, sizeof(where), "IDE-1 %02Xh", c->pmd_base);
        c->pmd = pmd32_connect(&c->ppi_pmd, &c->lock, where);
    }
    devio_map(c->ide_base, (uint8_t)(c->ide_base + 3), ide_read, ide_write, DEVIO_WRITE_WAIT);
    devio_map(c->pmd_base, (uint8_t)(c->pmd_base + 3), pmd_read, pmd_write, DEVIO_WRITE_WAIT);
    config_log("%s: IDE on %02Xh-%02Xh (%s), PMD32-SD 8255 on %02Xh-%02Xh%s", c->name, c->ide_base, c->ide_base + 3,
               c->disk ? image : "no disk", c->pmd_base, c->pmd_base + 3, c->pmd ? ", PMD32-SD connected" : "");
    return true;
}

void ide1_poll(void) {
    for (int i = 0; i < n_ide; i++) ide_disk_poll(&ide[i]->d);
}

void ide1_sd_leaving(void) {
    for (int i = 0; i < n_ide; i++) ide_disk_sd_leaving(&ide[i]->d);
}

void ide1_sd_back(void) {
    for (int i = 0; i < n_ide; i++) ide_disk_sd_back(&ide[i]->d);
}

const char *ide1_image(int n) {
    return n >= 0 && n < n_ide ? ide_disk_image(&ide[n]->d) : NULL;
}

void ide1_print(void) {
    for (int i = 0; i < n_ide; i++) {
        ide_t *c = ide[i];
        dpi_lock(&c->lock);
        uint8_t cw = c->ppi_ide.ctrl, pc = c->last_pc;
        dpi_unlock(&c->lock);
        if (c->pmd_base == c->ide_base + 4) sh_head(c->name, "%02Xh-%02Xh", c->ide_base, c->pmd_base + 3);
        else sh_head(c->name, "%02Xh-%02Xh, %02Xh-%02Xh", c->ide_base, c->ide_base + 3, c->pmd_base, c->pmd_base + 3);
        ide_disk_print(&c->d);
        if (c->pmd) sh_line("PMD32-SD", "8255 on %02Xh-%02Xh", c->pmd_base, c->pmd_base + 3);
        if (sh_detail()) sh_line("8255", "CW %02X, PC %02X, %lu strobes", cw, pc, (unsigned long)c->strobes);
    }
}
