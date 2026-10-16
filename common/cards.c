// Emulated SAPI cards, see cards.h.

#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "ini.h"
#include "config.h"
#include "pmd32.h"
#include "ide_disk.h"
#include "dpp1.h"
#include "ide1.h"
#include "dsm1.h"
#include "tape.h"
#include "ramdisk.h"
#include "systime.h"
#include "rtc72421.h"
#include "rpd1.h"
#include "rtc1.h"
#include "dsp1.h"
#include "shell.h"
#include "zrdhw.h"
#include "devio.h"
#include "cards.h"

#define PMD_SECTION "pmd32"

static bool pmd_on;
static char pmd_where[32];

// ---- the PMD32-SD unit ----

bool pmd32_connect(i8255_t *ppi, dpi_lock_t *lock, const char *where) {
    static char v[80], card[24] = "0:/PMD32";
    if (pmd_on) {
        config_log("PMD32-SD is connected to %s already, not to %s", pmd_where, where);
        return false;
    }
    if (config_get(PMD_SECTION, "card", v, sizeof(v)) && v[0]) {
        const char *p = v[0] == '/' ? v + 1 : v;
        if (strlen(p) < sizeof(card) - 4) snprintf(card, sizeof(card), "0:/%s", p);
    }
    pmd32_init(ppi, lock, card);
    for (int d = 0; d < PMD32_DRIVES; d++) {
        char k[8];
        static char w[8];
        snprintf(k, sizeof(k), "drive_%c", 'a' + d);
        if (!config_get(PMD_SECTION, k, v, sizeof(v)) || !v[0]) continue;
        snprintf(k, sizeof(k), "wp_%c", 'a' + d);
        bool wp = config_get(PMD_SECTION, k, w, sizeof(w)) && w[0] == '1';
        int r = pmd32_mount(d, v, wp);
        if (r) config_log("PMD32-SD %c: %s: %s", 'A' + d, v, pmd32_result_text(r));
    }
    pmd32_mount_default();
    pmd_on = true;
    snprintf(pmd_where, sizeof(pmd_where), "%s", where);
    config_log("PMD32-SD on %s, card %s", where, card);
    return true;
}

// a drive changed (command H from SAPI, or the console): kept in DPI.INI, as the real device keeps it in its EEPROM
void pmd32_drive_changed(int drive, const char *path, bool wp) {
    char k[8];
    snprintf(k, sizeof(k), "drive_%c", 'a' + drive);
    FRESULT fr = ini_set(CONFIG_PATH, PMD_SECTION, k, path);
    snprintf(k, sizeof(k), "wp_%c", 'a' + drive);
    if (fr == FR_OK) fr = ini_set(CONFIG_PATH, PMD_SECTION, k, wp ? "1" : "");
    config_log("PMD32-SD %c: %s%s%s", 'A' + drive, path[0] ? path : "ejected", wp ? " (wp)" : "",
               fr == FR_OK ? "" : ", DPI.INI not written");
}

static void pmd_print(void) {
    sh_head("PMD32-SD", "on %s", pmd_where);
    pmd32_print();
}

void cards_pmd_command(char *args) {

    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (!pmd_on) {
        printf("PMD32-SD is not connected (DPI.INI: [card.dpp] pmd_channel or [card.ide] pmd)\n");
        return;
    }
    if (!cmd) {
        pmd_print();
        return;
    }

    if (!strcmp(cmd, "list")) {
        pmd32_list();
        return;
    }
    char *drv = strtok_r(NULL, " ", &rest);
    int d = drv ? toupper((unsigned char)drv[0]) - 'A' : -1;
    if (d < 0 || d >= PMD32_DRIVES || drv[1]) {
        printf("usage: disk mount pmd <A-D> <image> [wp], disk eject pmd <A-D>\n");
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
        printf("usage: disk mount pmd <A-D> <image> [wp], disk eject pmd <A-D>\n");
        return;
    }
    pmd32_print();
}

// ---- all cards ----

// ---- ports: the physical cards in the rack and the emulated ones ----

// [bench] ports=JPR-1V:00-02,DSM-1V:10-17,ZRD-1V:60-63   cards that answer reads (and take writes)
//         write=RAM-1V:63                                  cards that only take writes there
// A range is "a-b" or "a" (hex, an 'h' may follow); "name:" in front names the card in the messages.
// a port as hex, always (10 = 10h), an 'h' may follow
static bool port_hex(const char *s, uint32_t *out) {
    char *e;
    unsigned long v = strtoul(s, &e, 16);
    if (e == s || (*e && !((*e == 'h' || *e == 'H') && !e[1])) || v > 0xFF) return false;
    *out = (uint32_t)v;
    return true;
}

static void bench_list(const char *key, bool read) {
    static char v[160], names[160];
    static size_t used;
    if (!config_get("bench", key, v, sizeof(v)) || !v[0]) return;
    char *rest = NULL;
    for (char *item = strtok_r(v, ", ", &rest); item; item = strtok_r(NULL, ", ", &rest)) {
        const char *name = "a card in the rack";
        char *colon = strchr(item, ':');
        if (colon) {
            *colon = 0;
            size_t n = strlen(item) + 1;
            if (used + n <= sizeof(names)) {
                memcpy(names + used, item, n);
                name = names + used;
                used += n;
            }
            item = colon + 1;
        }
        char *dash = strchr(item, '-');
        if (dash) *dash = 0;
        uint32_t a, b;
        if (!port_hex(item, &a) || !port_hex(dash ? dash + 1 : item, &b) || b < a) {
            config_log("DPI.INI [bench] %s: '%s' is not a port or a range (hex, e.g. 10-17)", key, item);
            continue;
        }
        devio_bench((uint8_t)a, (uint8_t)b, read, name);
    }
}

void cards_bench(void) {
    static bool done;
    if (done) return;
    done = true;
    bench_list("ports", true);
    bench_list("write", false);
}

void cards_port_check(const char *name) {
    int errors = devio_card_done();
    for (int i = 0; i < devio_messages(); i++) config_log("%s", devio_message(i));
    if (errors) config_log("%s is OFF the bus: a port collides (DPI.INI [bench] or the card's base), see 'ports'", name);
}

// one card: its ports are checked as it maps them
static void card(const char *name, bool (*init)(void)) {
    devio_card(name);
    init();
    cards_port_check(name);
}

void cards_init(void) {
    cards_bench();
    card("DPP-1", dpp1_init);
    card("IDE-1", ide1_init);
    card("DSM-1", dsm1_init);
    card("RAM disk", ramdisk_init);
    card("RTC 72421", rtc72421_init);
    card("RPD-1", rpd1_init);
    card("RTC-1", rtc1_init);
    card("DSP-1", dsp1_init);
    zrdhw_init();               // the real RAM disk as bus master (not a card of ours)
}

void cards_poll(void) {
    if (pmd_on) pmd32_poll();
    ide_disk_poll();
    dsm1_poll();
    ramdisk_poll();
    systime_poll();             // the RTC card reads the system time
    rtc72421_poll();
    rpd1_poll();
    rtc1_poll();
    dsp1_poll();
    zrdhw_poll();
}

void cards_reset(void) {
    dpp1_reset();
    ide1_reset();
    dsm1_reset();
    ramdisk_reset();
    rpd1_reset();
    rtc1_reset();
    dsp1_reset();
}

// in the order of their ports
void cards_print(void) {
    dsm1_print();
    if (dsm1_has_tape()) tape_print();
    rpd1_print();
    dpp1_print();
    if (pmd_on && !strncmp(pmd_where, "DPP", 3)) pmd_print();
    dsp1_print();
    ide1_print();
    if (pmd_on && strncmp(pmd_where, "DPP", 3)) pmd_print();
    ramdisk_print();
    rtc72421_print();
    rtc1_print();
}

// the SD card goes to the PC as a USB disk and comes back (common/usb.c)
void dpi_sd_leaving(void) {
    if (pmd_on) pmd32_sd_leaving();
    ide_disk_sd_leaving();
    tape_sd_leaving();
    ramdisk_sd_leaving();
    rpd1_sd_leaving();
    zrdhw_sd_leaving();
}

void dpi_sd_back(void) {
    if (pmd_on) pmd32_sd_back();
    ide_disk_sd_back();
    tape_sd_back();
    ramdisk_sd_back();
    rpd1_sd_back();
}
