// Emulated SAPI cards, see cards.h.

#include <ctype.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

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
#include "printer.h"
#include "shell.h"
#include "zrdhw.h"
#include "rdhex.h"
#include "devio.h"
#include "cards.h"
#include "benchcheck.h"
#include "repo_fs.h"
#include "bm.h"

#define PMD_SECTION "pmd32"

static bool pmd_on;
static char pmd_where[32];

// ---- the PMD32-SD unit ----

bool pmd32_connect(i8255_t *ppi, dpi_lock_t *lock, const char *where) {
    static char v[80], card[24] = "0:/PMD32";
    if (pmd_on) {
        config_problem("PMD32-SD is connected to %s already, not to %s", pmd_where, where);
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
        if (r) config_problem("PMD32-SD %c: %s: %s", 'A' + d, v, pmd32_result_text(r));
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
//         other=CGA-1V                                     cards without I/O ports: only listed ('bench')
// A range is "a-b" or "a" (hex, an 'h' may follow); "name:" in front names the card in the messages.
// Read once at the start; the console 'bench add|remove' edits DPI.INI and 'dpi restart' applies it.
// a port as hex, always (10 = 10h), an 'h' may follow
static bool port_hex(const char *s, uint32_t *out) {
    char *e;
    unsigned long v = strtoul(s, &e, 16);
    if (e == s || (*e && !((*e == 'h' || *e == 'H') && !e[1])) || v > 0xFF) return false;
    *out = (uint32_t)v;
    return true;
}

static const char *const bench_keys[3] = {"ports", "write", "other"};
static char bench_start[3][256];        // [bench] as it was read at the start
// buffers here are static: core 0 has 2 KB of stack

static void bench_list(const char *key, bool read) {
    static char v[256], names[256];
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
            config_problem("DPI.INI [bench] %s: '%s' is not a port or a range (hex, e.g. 10-17)", key, item);
            continue;
        }
        devio_bench((uint8_t)a, (uint8_t)b, read, name);
    }
}

void cards_bench(void) {
    static bool done;
    if (done) return;
    done = true;
    for (int k = 0; k < 3; k++) config_get("bench", bench_keys[k], bench_start[k], sizeof(bench_start[k]));
    bench_list("ports", true);
    bench_list("write", false);
}

// ---- console: bench, bench add, bench remove ----

// the cards of DPI.INI as they are now (maybe edited since the start), one entry per name and key
static int bench_read(bench_card_t *c, int max) {
    int n = 0;
    static char v[256];
    for (int k = 0; k < 3; k++) {
        if (!config_get("bench", bench_keys[k], v, sizeof(v))) continue;
        char *rest = NULL;
        for (char *item = strtok_r(v, ", ", &rest); item; item = strtok_r(NULL, ", ", &rest)) {
            char *colon = k < 2 ? strchr(item, ':') : NULL;
            const char *name = k == 2 ? item : colon ? item : "?";
            const char *range = k == 2 ? "" : colon ? colon + 1 : item;
            if (colon) *colon = 0;
            int i;
            for (i = 0; i < n && !(c[i].key == k && !strcasecmp(c[i].name, name)); i++) {}
            if (i == n) {
                if (n == max) break;
                snprintf(c[n].name, sizeof(c[n].name), "%s", name);
                c[n].ports[0] = 0;
                c[n].key = k;
                n++;
            }
            if (!range[0]) continue;
            size_t l = strlen(c[i].ports);
            char r[12];
            snprintf(r, sizeof(r), "%s", range);
            size_t rl = strlen(r);
            if (rl && (r[rl - 1] == 'h' || r[rl - 1] == 'H')) r[--rl] = 0;
            snprintf(c[i].ports + l, sizeof(c[i].ports) - l, "%s%sh", l ? ", " : "", r);
        }
    }
    return n;
}

void cards_bench_print(void) {
    bench_card_t c[16];                 // on the stack: static it took 1.3 KB of the small heap of the DPI-1
    int n = bench_read(c, 16);
    sh_head("bench", "physical cards in the rack (DPI.INI [bench])");
    if (!n) sh_line("none", "the DPI does not check collisions with physical cards ('bench add')");
    for (int i = 0; i < n; i++) {
        if (c[i].key == 2) sh_line(c[i].name, "no I/O ports");
        else sh_line(c[i].name, "%s%s", c[i].ports, c[i].key == 1 ? ", writes only" : "");
    }
    bool changed = false;
    for (int k = 0; k < 3; k++) {
        static char v[256];
        v[0] = 0;
        config_get("bench", bench_keys[k], v, sizeof(v));
        if (strcmp(v, bench_start[k])) changed = true;
    }
    if (changed) sh_line("changed", "%ssince the start: 'dpi restart' applies it%s", sh_red(), sh_off());
    bench_check_print();
    sh_hint("'cards' shows the emulated cards, 'ports' the map of the ports; 'bench check' checks the cards now");
}

int cards_bench_read(bench_card_t *c, int max) {
    return bench_read(c, max);
}

// the items of one key without the card 'name'
static bool bench_drop(int k, const char *name, char *out, size_t size) {
    static char v[256];
    out[0] = 0;
    if (!config_get("bench", bench_keys[k], v, sizeof(v))) return false;
    bool dropped = false;
    size_t o = 0, nl = strlen(name);
    char *rest = NULL;
    for (char *item = strtok_r(v, ", ", &rest); item; item = strtok_r(NULL, ", ", &rest)) {
        size_t il = strlen(item);
        if (!strncasecmp(item, name, nl) && (il == nl || item[nl] == ':')) {
            dropped = true;
            continue;
        }
        o += (size_t)snprintf(out + o, o < size ? size - o : 0, "%s%s", o ? "," : "", item);
    }
    return dropped;
}

// bench remove <name>: true if it was there
bool cards_bench_remove(const char *name) {
    bool found = false;
    static char v[256];
    for (int k = 0; k < 3; k++) {
        if (bench_drop(k, name, v, sizeof(v))) {
            found = true;
            if (ini_set(CONFIG_PATH, "bench", bench_keys[k], v) != FR_OK) {
                printf("DPI.INI could not be written\n");
                return true;
            }
        }
    }
    if (found) bench_check_run();           // the results without it at once (the console prints them next)
    return found;
}

// bench add <name> [ports] [writes]: ports "50-57" or "60-63,68" (hex); none = a card without I/O ports
const char *cards_bench_add(const char *name, const char *ports, bool writes) {
    if (!name[0] || strpbrk(name, ":,; =[]") || strlen(name) > 16) return "a name of up to 16 characters, no : , ; =";
    static char items[256], p[80], v[256], nv[320];
    items[0] = 0;
    size_t o = 0;
    if (ports) {
        snprintf(p, sizeof(p), "%s", ports);
        char *rest = NULL;
        for (char *r = strtok_r(p, ",", &rest); r; r = strtok_r(NULL, ",", &rest)) {
            char a_[12];
            snprintf(a_, sizeof(a_), "%s", r);
            char *dash = strchr(a_, '-');
            if (dash) *dash = 0;
            uint32_t a, b;
            if (!port_hex(a_, &a) || !port_hex(dash ? dash + 1 : a_, &b) || b < a) return "ports: hex, e.g. 50-57 or 60-63,68";
            o += (size_t)snprintf(items + o, sizeof(items) - o, "%s%s:%s", o ? "," : "", name, r);
        }
    }
    cards_bench_remove(name);                  // add = set: the card gets just these ports
    int k = !ports ? 2 : writes ? 1 : 0;
    v[0] = 0;
    config_get("bench", bench_keys[k], v, sizeof(v));
    if (ports) snprintf(nv, sizeof(nv), "%s%s%s", v, v[0] ? "," : "", items);
    else snprintf(nv, sizeof(nv), "%s%s%s", v, v[0] ? "," : "", name);
    if (strlen(nv) > 250) return "[bench] would be too long";
    if (ini_set(CONFIG_PATH, "bench", bench_keys[k], nv) != FR_OK) return "DPI.INI could not be written";
    bench_check_run();
    return NULL;
}

void cards_port_check(const char *name) {
    int errors = devio_card_done();
    for (int i = 0; i < devio_messages(); i++) {             // collisions are problems, warnings only notes
        const char *m = devio_message(i);
        if (!strncmp(m, "warning", 7)) config_log("%s", m);
        else config_problem("%s", m);
    }
    if (errors) config_problem("%s is OFF the bus: a port collides (DPI.INI [bench] or the card's base), see 'ports'", name);
}

// one card: its ports are checked as it maps them
// the emulated cards: the name for messages, the section of DPI.INI, a short name for 'card on|off', where the
// port of a card that is off comes from (its key, or the default)
static const struct {
    const char *name, *section, *alias, *base_key;
    uint8_t base;
    bool (*init)(void);
} card_list[] = {
    {"DPP-1", "card.dpp", "dpp", "base", 0x28, dpp1_init},
    {"IDE-1", "card.ide", "ide", "ide_base", 0x58, ide1_init},
    {"DSM-1", "card.dsm", "dsm", "base", 0x10, dsm1_init},
    {"RAM disk", "card.zrd", "zrd", "base", 0x60, ramdisk_init},
    {"RMD-1", "card.rmd", "rmd", "base", 0x40, rmd1_init},
    {"RTC 72421", "card.rtc", "rtc", "base", 0x70, rtc72421_init},
    {"RPD-1", "card.rpd", "rpd", NULL, 0x20, rpd1_init},
    {"RTC-1", "card.rtc1", "rtc1", "base", 0xA0, rtc1_init},
    {"DSP-1", "card.dsp", "dsp", NULL, 0x48, dsp1_init},
};
#define CARDS (sizeof(card_list) / sizeof(card_list[0]))

static struct {
    char name[16];
    uint8_t port;
    const char *section;
} off[CARDS];
static int n_off;

static bool turned_off(const char *section) {
    char v[8];
    return config_get(section, "enable", v, sizeof(v)) &&
           (v[0] == '0' || !strcasecmp(v, "no") || !strcasecmp(v, "off") || !strcasecmp(v, "false"));
}

static void card(int i) {
    static char v[24];
    if (!config_get(card_list[i].section, "type", v, sizeof(v)) || !v[0]) return;     // not configured
    if (turned_off(card_list[i].section)) {
        uint32_t n = card_list[i].base;
        static char b[8];
        if (card_list[i].base_key && config_get(card_list[i].section, card_list[i].base_key, b, sizeof(b))) {
            if (!config_num(b, 0xFF, &n)) n = card_list[i].base;
        }
        snprintf(off[n_off].name, sizeof(off[0].name), "%s", v);
        off[n_off].port = (uint8_t)n;
        off[n_off].section = card_list[i].section;
        n_off++;
        config_log("%s %02Xh: off (DPI.INI [%s] enable=0)", v, (unsigned)n, card_list[i].section);
        return;
    }
    devio_card(card_list[i].name);
    card_list[i].init();
    cards_port_check(card_list[i].name);
}

void cards_init(void) {
    cards_bench();
    for (size_t i = 0; i < CARDS; i++) card((int)i);
    zrdhw_init();               // the real RAM disk as bus master (not a card of ours)
}

int cards_off(void) {
    return n_off;
}

const char *cards_off_name(int i) {
    return i >= 0 && i < n_off ? off[i].name : "";
}

uint8_t cards_off_port(int i) {
    return i >= 0 && i < n_off ? off[i].port : 0;
}

const char *cards_off_section(int i) {
    return i >= 0 && i < n_off ? off[i].section : "";
}

const char *cards_enable(const char *which, bool on, const char **section) {
    for (size_t i = 0; i < CARDS; i++) {
        static char type[24];
        bool has = config_get(card_list[i].section, "type", type, sizeof(type)) && type[0];
        if (strcasecmp(which, card_list[i].name) && strcasecmp(which, card_list[i].section) &&
            strcasecmp(which, card_list[i].alias) && !(has && !strcasecmp(which, type))) {
            continue;
        }
        if (section) *section = card_list[i].section;
        if (!has) return "this card is not in DPI.INI (no type=)";
        // enable=1 is the default: written as 1 so that the line stays where the user sees it
        if (repo_config_set(card_list[i].section, "enable", on ? "1" : "0")) return "DPI.INI could not be written";
        return NULL;
    }
    return "no such card: DPP-1, IDE-1, DSM-1, RAM disk (zrd), RTC 72421 (rtc), RPD-1, RTC-1, DSP-1, RMD-1";
}

// PMD32-SD runs from the main loop in real time, and the BIOS gives it 5 ms per byte, 4 tries, then "R/W err!" and
// waits for a key: 2026-10-19 the night soak hung 30x in DIR D: while the DPI saved 64 KB of the ZRMD-1 (~7 ms per
// 4 KB step) or ran 'bench check' (DPI.INI read line by line once per key, tens of ms). So it is also served from
// inside such work: per INI line (ini.c), between the SD writes of a RAM disk job and after each bus master session.
void cards_rt_poll(void) {
    if (pmd_on) pmd32_poll();           // it guards itself against being entered twice
}

void bm_z80_runs(void) {
    cards_rt_poll();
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
    rdhex_poll();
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
    rmd1_print();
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
    printer_sd_leaving();
    rdhex_sd_leaving();
}

void dpi_sd_back(void) {
    if (pmd_on) pmd32_sd_back();
    ide_disk_sd_back();
    tape_sd_back();
    ramdisk_sd_back();
    rpd1_sd_back();
}
