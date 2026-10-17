// IDE-1, see ide1.h. Port C of the IDE 8255 drives the IDE control lines through 7406/7407 (a 1 asserts the
// active low signal): PC0-2 DA0-2, PC3 /CS1FX, PC4 /CS3FX, PC5 /DIOW, PC6 /DIOR, PC7 /RESET. As in SAPIemu
// (src/cards/ide1.cpp): a register is read at the rising edge of PC6 (the Z80 then reads PB = D8-15 and PA = D0-7),
// written at the falling edge of PC5 from the PA/PB output latches; PC7 rising resets the disk. The lines count
// only while port C is an output (CW 80h or 92h).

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
#include "ide_disk.h"
#include "ide1.h"
#include "shell.h"

#define SECTION "card.ide"

enum { PC_CS1 = 0x08, PC_CS3 = 0x10, PC_DIOW = 0x20, PC_DIOR = 0x40, PC_RESET = 0x80 };

static i8255_t ppi_ide, ppi_pmd;
static dpi_lock_t lock;
static uint8_t ide_base = 0x58, pmd_base = 0x5C;
static bool on, disk, pmd;
static uint8_t last_pc;
static uint32_t strobes;

// port C changed (lock held): the IDE signals
static void __not_in_flash_func(pc_changed)(void) {
    uint8_t pc = (ppi_ide.ctrl & 0x09) == 0 ? ppi_ide.out_c : 0;
    uint8_t rising = (uint8_t)(pc & ~last_pc), falling = (uint8_t)(last_pc & ~pc);
    if (rising & PC_RESET) ide_disk_reset();
    bool cs1 = (pc & PC_CS1) != 0, cs3 = (pc & PC_CS3) != 0;
    if ((rising & PC_DIOR) && (cs1 || cs3)) {
        int reg = pc & 7;
        uint16_t w = ide_disk_read_reg(cs1, reg);
        ppi_ide.pins_a = (uint8_t)w;
        ppi_ide.pins_b = (reg == 0 && cs1) ? (uint8_t)(w >> 8) : 0xFF;     // 8-bit registers: D8-D15 float
        strobes++;
    }
    bool cs1w = (last_pc & PC_CS1) != 0, cs3w = (last_pc & PC_CS3) != 0;
    if ((falling & PC_DIOW) && (cs1w || cs3w)) {                            // the disk latches at the end of /DIOW
        ide_disk_write_reg(cs1w, last_pc & 7, (uint16_t)(ppi_ide.out_a | (ppi_ide.out_b << 8)));
        strobes++;
    }
    last_pc = pc;
}

static uint8_t __not_in_flash_func(ide_read)(uint8_t port) {
    dpi_lock(&lock);
    uint8_t v = i8255_read(&ppi_ide, port & 3);
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(ide_write)(uint8_t port, uint8_t data) {
    dpi_lock(&lock);
    i8255_write(&ppi_ide, port & 3, data);
    if ((port & 3) >= 2) pc_changed();  // port C, or the control word (mode set clears port C, bit set/reset)
    dpi_unlock(&lock);
}

static uint8_t __not_in_flash_func(pmd_read)(uint8_t port) {
    dpi_lock(&lock);
    uint8_t v = i8255_read(&ppi_pmd, port & 3);
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(pmd_write)(uint8_t port, uint8_t data) {
    dpi_lock(&lock);
    i8255_write(&ppi_pmd, port & 3, data);
    dpi_unlock(&lock);
}

void ide1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    i8255_reset(&ppi_ide);
    i8255_reset(&ppi_pmd);
    ppi_ide.pins_a = ppi_ide.pins_b = 0xFF;
    last_pc = 0;
    dpi_unlock(&lock);
}

static bool yes(const char *v) {
    return v[0] == '1' || !strcasecmp(v, "yes") || !strcasecmp(v, "on") || !strcasecmp(v, "true");
}

// over a restart of the DPI (warm.h)
static void keep_save(void *buf) {
    i8255_kept_t *k = buf;
    dpi_lock(&lock);
    i8255_save(&ppi_ide, &k[0]);
    i8255_save(&ppi_pmd, &k[1]);
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    const i8255_kept_t *k = buf;
    i8255_restore(&ppi_ide, &k[0]);
    i8255_restore(&ppi_pmd, &k[1]);
}

bool ide1_init(void) {
    static char v[64], image[64] = "/IDE/SAPI_HDD.IMG";
    uint32_t n, create_mb = 128;
    bool ro = false;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "IDE-1") != 0) {
        config_problem("DPI.INI [" SECTION "] type=%s: only IDE-1 here, card off", v);
        return false;
    }
    if (config_get(SECTION, "enable", v, sizeof(v)) && !yes(v) && v[0]) return false;
    if (config_get(SECTION, "ide_base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &n) && (n & 3) == 0) ide_base = (uint8_t)n;
        else config_problem("DPI.INI [" SECTION "] ide_base=%s: a multiple of 4, 58h kept", v);
    }
    if (config_get(SECTION, "pmd_base", v, sizeof(v))) {
        if (config_num(v, 0xFC, &n) && (n & 3) == 0) pmd_base = (uint8_t)n;
        else config_problem("DPI.INI [" SECTION "] pmd_base=%s: a multiple of 4, 5Ch kept", v);
    }
    if (config_get(SECTION, "image", v, sizeof(v))) strcpy(image, v);
    if (config_get(SECTION, "create_mb", v, sizeof(v)) && !config_num(v, 2048, &create_mb)) {
        config_problem("DPI.INI [" SECTION "] create_mb=%s: 0-2048, 128 kept", v);
        create_mb = 128;
    }
    if (config_get(SECTION, "readonly", v, sizeof(v))) ro = yes(v);
    if (config_get(SECTION, "pmd", v, sizeof(v))) pmd = yes(v);

    i8255_init(&ppi_ide);
    i8255_init(&ppi_pmd);
    static char tag[24];
    snprintf(tag, sizeof(tag), "IDE-1 %02Xh %02Xh 8255", ide_base, pmd_base);
    warm_keep(tag, 2 * sizeof(i8255_kept_t), keep_save, keep_restore);
    ide_disk_init(&lock);
    disk = image[0] && ide_disk_open(image, ro, create_mb);
    on = true;
    if (pmd) {
        char where[24];
        snprintf(where, sizeof(where), "IDE-1 %02Xh", pmd_base);
        pmd = pmd32_connect(&ppi_pmd, &lock, where);
    }
    devio_map(ide_base, (uint8_t)(ide_base + 3), ide_read, ide_write, DEVIO_WRITE_WAIT);
    devio_map(pmd_base, (uint8_t)(pmd_base + 3), pmd_read, pmd_write, DEVIO_WRITE_WAIT);
    config_log("IDE-1: IDE on %02Xh-%02Xh (%s), PMD32-SD 8255 on %02Xh-%02Xh%s", ide_base, ide_base + 3,
               disk ? image : "no disk", pmd_base, pmd_base + 3, pmd ? ", PMD32-SD connected" : "");
    return true;
}

void ide1_print(void) {
    if (!on) return;
    dpi_lock(&lock);
    uint8_t cw = ppi_ide.ctrl, pc = last_pc;
    dpi_unlock(&lock);
    sh_head("IDE-1", "%02Xh-%02Xh", ide_base, pmd_base + 3);
    ide_disk_print();
    if (pmd) sh_line("PMD32-SD", "8255 on %02Xh-%02Xh", pmd_base, pmd_base + 3);
    if (sh_detail()) sh_line("8255", "CW %02X, PC %02X, %lu strobes", cw, pc, (unsigned long)strobes);
}
