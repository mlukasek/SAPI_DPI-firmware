// DPP-1 with a PMD32-SD, see dpp1.h. Ports of the card: devio handlers on core 1, every 8255 access under the lock
// it shares with the PMD32-SD on core 0.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "i8255.h"
#include "ini.h"
#include "config.h"
#include "pmd32.h"
#include "dpp1.h"

#define SECTION "card.pmd"

static i8255_t ppi[2];
static dpi_lock_t lock;
static uint8_t base = 0x28;
static int pmd_channel = 1;             // index: 0 = channel 1, 1 = channel 2
static bool on;
static char card[24] = "0:/PMD32";

static uint8_t __not_in_flash_func(dpp_read)(uint8_t port) {
    dpi_lock(&lock);
    uint8_t v = i8255_read(&ppi[(port >> 2) & 1], port & 3);
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(dpp_write)(uint8_t port, uint8_t data) {
    dpi_lock(&lock);
    i8255_write(&ppi[(port >> 2) & 1], port & 3, data);
    dpi_unlock(&lock);
}

void dpp1_reset(void) {
    dpi_lock(&lock);
    i8255_reset(&ppi[0]);
    i8255_reset(&ppi[1]);
    dpi_unlock(&lock);
}

// a drive changed (command H from SAPI, or the console): kept in DPI.INI, as the real device keeps it in its EEPROM
void pmd32_drive_changed(int drive, const char *path, bool wp) {
    char k[8];
    snprintf(k, sizeof(k), "drive_%c", 'a' + drive);
    FRESULT fr = ini_set(CONFIG_PATH, SECTION, k, path);
    snprintf(k, sizeof(k), "wp_%c", 'a' + drive);
    if (fr == FR_OK) fr = ini_set(CONFIG_PATH, SECTION, k, wp ? "1" : "");
    config_log("PMD32-SD %c: %s%s%s", 'A' + drive, path[0] ? path : "ejected", wp ? " (wp)" : "",
               fr == FR_OK ? "" : ", DPI.INI not written");
}

bool dpp1_init(void) {
    static char v[80];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "DPP-1") != 0) {
        config_log("DPI.INI [" SECTION "] type=%s: only DPP-1 is known, card off", v);
        return false;
    }
    if (config_get(SECTION, "enable", v, sizeof(v)) && (v[0] == '0' || !strcasecmp(v, "no") || !strcasecmp(v, "off")))
        return false;
    if (config_get(SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0x38, &n) && (n & 7) == 0) base = (uint8_t)n;
        else config_log("DPI.INI [" SECTION "] base=%s: 00h-38h in steps of 8 (switch S1), 28h kept", v);
    }
    if (config_get(SECTION, "pmd_channel", v, sizeof(v))) {
        if (!strcmp(v, "1") || !strcmp(v, "2")) pmd_channel = v[0] - '1';
        else config_log("DPI.INI [" SECTION "] pmd_channel=%s: 1 or 2, 2 kept", v);
    }
    if (config_get(SECTION, "pmd_card", v, sizeof(v)) && v[0]) {
        const char *p = v[0] == '/' ? v + 1 : v;
        if (strlen(p) < sizeof(card) - 4) snprintf(card, sizeof(card), "0:/%s", p);
    }
    dpp1_reset();
    pmd32_init(&ppi[pmd_channel], &lock, card);
    for (int d = 0; d < PMD32_DRIVES; d++) {
        char k[8];
        snprintf(k, sizeof(k), "drive_%c", 'a' + d);
        if (!config_get(SECTION, k, v, sizeof(v)) || !v[0]) continue;
        static char w[8];
        snprintf(k, sizeof(k), "wp_%c", 'a' + d);
        bool wp = config_get(SECTION, k, w, sizeof(w)) && w[0] == '1';
        int r = pmd32_mount(d, v, wp);
        if (r) config_log("PMD32-SD %c: %s: %s", 'A' + d, v, pmd32_result_text(r));
    }
    pmd32_mount_default();
    devio_map(base, (uint8_t)(base + 7), dpp_read, dpp_write, DEVIO_WRITE_WAIT);
    on = true;
    config_log("DPP-1 on %02Xh-%02Xh, PMD32-SD on channel %d (%02Xh-%02Xh), card %s", base, base + 7, pmd_channel + 1,
               base + 4 * pmd_channel, base + 4 * pmd_channel + 3, card);
    return true;
}

void dpp1_poll(void) {
    if (on) pmd32_poll();
}

void dpp1_print(void) {
    if (!on) {
        printf("DPP-1 off (no [" SECTION "] type=DPP-1 in DPI.INI)\n");
        return;
    }
    dpi_lock(&lock);
    i8255_t c = ppi[pmd_channel];
    dpi_unlock(&lock);
    printf("DPP-1 on %02Xh-%02Xh, PMD32-SD on channel %d: 8255 CW %02X, /OBF %d, IBF %d, INTE1 %d, INTE2 %d\n", base,
           base + 7, pmd_channel + 1, c.ctrl, !c.obf_a, c.ibf_a, c.inte1, c.inte2);
    pmd32_print();
}

// pmd mount <A-D> <image> [wp] | eject <A-D> | list
void dpp1_command(char *args) {
    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (!cmd) {
        dpp1_print();
        return;
    }
    if (!on) {
        printf("DPP-1 is off\n");
        return;
    }
    if (!strcmp(cmd, "list")) {
        pmd32_list();
        return;
    }
    char *drv = strtok_r(NULL, " ", &rest);
    int d = drv ? toupper((unsigned char)drv[0]) - 'A' : -1;
    if (d < 0 || d >= PMD32_DRIVES || drv[1]) {
        printf("usage: pmd [list | mount <A-D> <image> [wp] | eject <A-D>]\n");
        return;
    }
    if (!strcmp(cmd, "eject")) {
        pmd32_eject(d);
        pmd32_drive_changed(d, "", false);
    } else if (!strcmp(cmd, "mount") && rest && *rest) {
        bool wp = false;
        size_t n = strlen(rest);
        if (n > 3 && !strcmp(rest + n - 3, " wp")) {
            wp = true;
            rest[n - 3] = 0;
        }
        int r = pmd32_mount(d, rest, wp);
        if (r) printf("%c: %s: %s\n", 'A' + d, rest, pmd32_result_text(r));
        else pmd32_drive_changed(d, rest, wp);
    } else {
        printf("usage: pmd [list | mount <A-D> <image> [wp] | eject <A-D>]\n");
        return;
    }
    pmd32_print();
}

// the SD card goes to the PC as a USB disk and comes back (common/usb.c)
void dpi_sd_leaving(void) {
    if (on) pmd32_sd_leaving();
}

void dpi_sd_back(void) {
    if (on) pmd32_sd_back();
}
