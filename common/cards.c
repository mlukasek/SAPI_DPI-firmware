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
#include "pool.h"
#include "sdhealth.h"
#include "filecopy.h"
#include "ftpd.h"
#if defined(DPI_BOARD_DPI1)
#include "fdc.h"
#endif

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
        if (read && !strncasecmp(name, "DSM-1", 5)) {  // its 6402 UARTs: data +2, modem control +0 (channel B +4)
            if (b >= a + 2) bm_uart_port((uint8_t)(a + 2), (uint8_t)a);
            if (b >= a + 6) bm_uart_port((uint8_t)(a + 6), (uint8_t)(a + 4));
        }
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

// The emulated cards: the name for messages, the section of DPI.INI, a short name for 'card on|off', where the
// port of a card that is off comes from (its key, or the default). For 'card add' and the web (2026-10-19): the
// type= values it takes (the first is the default), what it is, its ports from the base (no key: fixed) and more of
// its own, the keys a new section gets besides type= and the base, and the RAM it takes from the pool (pool.h).
// Several pieces (2026-10-19, Martin: serial cards, RAM disks, DPP-1, IDE-1): init_n instead of init, max pieces,
// the next one in [<section>.2] on a base moved by step (up to base_max); keys2 for it ('#' in a value: the number
// of the piece, "" for the first, so that images differ; "+4": the base + 4).
static const struct {
    const char *name, *section, *alias, *base_key;
    uint8_t base;
    bool (*init)(void);
    bool (*init_n)(const char *section, int n);
    uint8_t max, step, base_min, base_max;
    const char *types, *what;
    uint8_t span, base2, span2;
    const char *keys, *keys2;
    uint16_t ram;
} card_list[] = {
    {"DPP-1", "card.dpp", "dpp", "base", 0x28, NULL, dpp1_init, 2, 8, 0x00, 0x38, "DPP-1",
     "two 8255 parallel ports, PMD32-SD on channel 2", 8, 0, 0, "pmd_channel=2", "pmd_channel=0", 0},
    {"IDE-1", "card.ide", "ide", "ide_base", 0x58, NULL, ide1_init, 2, 8, 0x00, 0xF8, "IDE-1",
     "IDE disk as an image on the SD card", 8, 0, 0, "pmd_base=+4|image=/IDE/SAPI_HDD#.IMG", NULL, 0},
    {"DSM-1", "card.dsm", "dsm", "base", 0x10, NULL, dsm1_init, 2, 4, 0x10, 0x1C, "DSM-1|DSM-1V",
     "serial line and cassette (DSM-1V: two lines), to USB or TCP", 4, 0, 0, "backend=usb", "backend=telnet:2324", 0},
    {"RAM disk", "card.zrd", "zrd", "base", 0x60, NULL, ramdisk_init, 2, 4, 0x00, 0xFC, "ZRD-1V|ZRMD-1",
     "RAM disk of 4 MB, an image on the SD card", 4, 0, 0, "image=/RAMDISK/RD#.BIN", NULL, 3072},
    {"RMD-1", "card.rmd", "rmd", "base", 0x40, NULL, rmd1_init, 2, 8, 0x00, 0xF8, "RMD-1|RMD-1Z",
     "RAM disk of 1 MB, an image on the SD card", 6, 0, 0, "size=1024", NULL, 1536},
    {"RTC 72421", "card.rtc", "rtc", "base", 0x70, rtc72421_init, NULL, 1, 16, 0, 0xF0, "RTC-72421|ZRMD-1-RTC",
     "clock 72421 (as on the ZRMD-1) with the time of the DPI", 16, 0, 0, "", NULL, 0},
    {"RPD-1", "card.rpd", "rpd", NULL, 0x20, rpd1_init, NULL, 1, 0, 0, 0, "RPD-1",
     "8-inch floppy controller, the disks as images", 6, 0x3C, 4, "folder=/PMD32", NULL, 8192},
    {"RTC-1", "card.rtc1", "rtc1", "base", 0xA0, rtc1_init, NULL, 1, 16, 0, 0xF0, "RTC-1",
     "clock card with the time of the DPI", 16, 0, 0, "", NULL, 0},
    {"DSP-1", "card.dsp", "dsp", NULL, 0x48, dsp1_init, NULL, 1, 0, 0, 0, "DSP-1", "two 8251 serial lines, to TCP",
     5, 0, 0, "backend_x2=raw:2325|backend_x3=raw:2326", NULL, 4192},
#if defined(DPI_BOARD_DPI1)                 // DMA by bus master into the memory of SAPI: the DPI-1 only (fdc.h)
    {"FDC-1", "card.fdc", "fdc", NULL, 0x04, fdc1_init, NULL, 1, 0, 0, 0, "FDC-1",
     "floppy controller 8272 with DMA 8257, disks as images (not with MFC-1A)", 12, 0, 0, "folder=/FDC", NULL, 3500},
    {"MFC-1A", "card.mfc", "mfc", NULL, 0x04, mfc1a_init, NULL, 1, 0, 0, 0, "MFC-1A",
     "floppy controller 8272 with DMA 8257, disks as images (not with FDC-1)", 12, 0, 0, "folder=/FDC", NULL, 3500},
#endif
};
#define CARDS (sizeof(card_list) / sizeof(card_list[0]))

// the section and the name of piece n ("card.dsm.2", "DSM-1 #2"): kept, devio and the lists point at them
static const char *section_of(int i, int n) {
    static char s[CARDS][CARD_MAX][24];
    if (!s[i][n][0]) {
        if (n) snprintf(s[i][n], sizeof(s[0][0]), "%s.%d", card_list[i].section, n + 1);
        else snprintf(s[i][n], sizeof(s[0][0]), "%s", card_list[i].section);
    }
    return s[i][n];
}

static const char *name_of(int i, int n) {
    static char s[CARDS][CARD_MAX][20];
    if (!s[i][n][0]) {
        if (n) snprintf(s[i][n], sizeof(s[0][0]), "%s #%d", card_list[i].name, n + 1);
        else snprintf(s[i][n], sizeof(s[0][0]), "%s", card_list[i].name);
    }
    return s[i][n];
}

static struct {
    char name[20];
    uint8_t port;
    const char *section;
} off[CARDS * CARD_MAX];
static int n_off;

static bool turned_off(const char *section) {
    char v[8];
    return config_get(section, "enable", v, sizeof(v)) &&
           (v[0] == '0' || !strcasecmp(v, "no") || !strcasecmp(v, "off") || !strcasecmp(v, "false"));
}

static bool in_ini(int i, int n) {
    char t[24];
    return config_get(section_of(i, n), "type", t, sizeof(t)) && t[0];
}

static uint8_t port_of(int i, int n) {
    uint32_t p = card_list[i].base;
    char b[8];
    if (card_list[i].base_key && config_get(section_of(i, n), card_list[i].base_key, b, sizeof(b))) {
        if (!config_num(b, 0xFF, &p)) p = card_list[i].base;
    }
    return (uint8_t)p;
}

static void card(int i, int n) {
    static char v[24];
    const char *sec = section_of(i, n);
    if (!config_get(sec, "type", v, sizeof(v)) || !v[0]) return;      // not configured
    if (turned_off(sec)) {
        uint8_t p = port_of(i, n);
        snprintf(off[n_off].name, sizeof(off[0].name), "%s%s", v, n ? name_of(i, n) + strlen(card_list[i].name) : "");
        off[n_off].port = p;
        off[n_off].section = sec;
        n_off++;
        config_log("%s %02Xh: off (DPI.INI [%s] enable=0)", v, (unsigned)p, sec);
        return;
    }
    devio_card(name_of(i, n));
    if (card_list[i].init_n) card_list[i].init_n(sec, n);
    else card_list[i].init();
    cards_port_check(name_of(i, n));
}

void __attribute__((weak)) dpi_serve_ms(uint32_t ms) {
    sleep_ms(ms);
}

// how long each card took to start (console 'dpi boot', 2026-10-26)
static uint32_t init_us[CARDS + 1];

void cards_init(void) {
    cards_bench();
    for (size_t i = 0; i < CARDS; i++) {
        uint32_t t0 = time_us_32();
        for (int n = 0; n < card_list[i].max; n++) card((int)i, n);
        init_us[i] = time_us_32() - t0;
    }
    uint32_t t0 = time_us_32();
    zrdhw_init();               // the real RAM disk as bus master (not a card of ours)
    init_us[CARDS] = time_us_32() - t0;
}

void cards_init_print(void) {
    for (size_t i = 0; i <= CARDS; i++) {
        if (init_us[i] >= 1000u) {
            printf("    %-20s %7lu us\n", i < CARDS ? card_list[i].name : "ZRD-1V (bus master)",
                   (unsigned long)init_us[i]);
        }
    }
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

// ---- finding, adding and removing a card (2026-10-19) ----

// the n-th of the '|' separated values of list into out; false: no more
static bool nth_of(const char *list, int n, char *out, size_t size) {
    while (n-- > 0) {
        list = strchr(list, '|');
        if (!list) return false;
        list++;
    }
    size_t len = strcspn(list, "|");
    if (!len) return false;
    snprintf(out, size, "%.*s", (int)len, list);
    return true;
}

// A card by a section ("card.dsm.2"), or by its name, alias or one of its type= values, optionally with the piece
// ("DSM-1 #2", "dsm#2"; without it the first piece); *n the piece (-1: none said), the type= to write into type.
static int find_card(const char *which, int *n, char *type, size_t size) {
    char w[32];
    snprintf(w, sizeof(w), "%s", which);
    *n = -1;
    char *hash = strchr(w, '#');
    if (hash) {
        int k = atoi(hash + 1);
        if (k < 1 || k > CARD_MAX) return -1;
        *n = k - 1;
        while (hash > w && hash[-1] == ' ') hash--;
        *hash = 0;
    }
    for (size_t i = 0; i < CARDS; i++) {
        for (int k = 0; k < card_list[i].max; k++) {
            if (!strcasecmp(w, section_of((int)i, k))) {
                *n = k;
                if (type && !(config_get(section_of((int)i, k), "type", type, size) && type[0])) {
                    nth_of(card_list[i].types, 0, type, size);
                }
                return (int)i;
            }
        }
        bool named = !strcasecmp(w, card_list[i].name) || !strcasecmp(w, card_list[i].alias);
        char t[24];
        for (int k = 0; nth_of(card_list[i].types, k, t, sizeof(t)); k++) {
            if (named ? k == 0 : !strcasecmp(w, t)) {
                if (type) snprintf(type, size, "%s", t);
                if (*n >= card_list[i].max) return -1;
                return (int)i;
            }
        }
    }
    return -1;
}

const char *cards_enable(const char *which, bool on, const char **section) {
    int n;
    int i = find_card(which, &n, NULL, 0);
    if (i < 0) return "no such card ('card list'; the second piece: 'dsm #2')";
    if (n < 0) n = 0;
    const char *sec = section_of(i, n);
    if (section) *section = sec;
    if (!in_ini(i, n)) return "this card is not in DPI.INI (no type=)";
    // enable=1 is the default: written as 1 so that the line stays where the user sees it
    if (repo_config_set(sec, "enable", on ? "1" : "0")) return "DPI.INI could not be written";
    return NULL;
}

// the first port of [first, first + n) a running card or a card of [bench] has; -1 = all free
// a card that runs, but is off or gone in DPI.INI now: it leaves the bus at the next start
static bool leaving(const char *owner) {
    for (size_t c = 0; c < CARDS; c++) {
        for (int k = 0; k < card_list[c].max; k++) {
            if (strcmp(owner, name_of((int)c, k))) continue;
            return !in_ini((int)c, k) || turned_off(section_of((int)c, k));
        }
    }
    return false;
}

static int taken_port(uint32_t first, int n) {
    for (uint32_t p = first; p < first + (uint32_t)n && p < 256; p++) {
        const char *o = devio_owner((uint8_t)p);
        if ((o && !leaving(o)) || devio_bench_name((uint8_t)p)) return (int)p;
    }
    return -1;
}

// ports the cards in DPI.INI will take (on or off): another piece must not land there; read once per 'card add'
// (every config_get reads the file)
static uint32_t planned_bits[8], planned_on_bits[8];     // all the cards of DPI.INI, those that are on
static const char *planned_off_name;    // a card that is off on the ports asked for (an alternative: FDC-1, MFC-1A)

static void plan_ports(void) {
    memset(planned_bits, 0, sizeof(planned_bits));
    memset(planned_on_bits, 0, sizeof(planned_on_bits));
    for (size_t c = 0; c < CARDS; c++) {
        for (int k = 0; k < card_list[c].max; k++) {
            if (!in_ini((int)c, k)) continue;
            bool on = !turned_off(section_of((int)c, k));
            uint32_t b = port_of((int)c, k);
            for (uint32_t p = b; p < b + card_list[c].span && p < 256; p++) {
                planned_bits[p >> 5] |= 1u << (p & 31);
                if (on) planned_on_bits[p >> 5] |= 1u << (p & 31);
            }
        }
    }
}

static bool planned(uint32_t first, int span) {
    for (uint32_t p = first; p < first + (uint32_t)span && p < 256; p++) {
        if (planned_bits[p >> 5] & (1u << (p & 31))) return true;
    }
    return false;
}

static bool planned_on(uint32_t first, int span) {
    for (uint32_t p = first; p < first + (uint32_t)span && p < 256; p++) {
        if (planned_on_bits[p >> 5] & (1u << (p & 31))) return true;
    }
    return false;
}

// the name of a card that is off in DPI.INI on these ports, NULL = none
static const char *off_there(uint32_t first, int span) {
    for (size_t c = 0; c < CARDS; c++) {
        for (int k = 0; k < card_list[c].max; k++) {
            if (!in_ini((int)c, k) || !turned_off(section_of((int)c, k))) continue;
            uint32_t b = port_of((int)c, k);
            if (first < b + card_list[c].span && b < first + (uint32_t)span) return name_of((int)c, k);
        }
    }
    return NULL;
}

// the value of a key of a new section: '#' the number of the piece ("" for the first), "+4" the base + 4
static void key_value(const char *v, int n, uint32_t base, char *out, size_t size) {
    if (v[0] == '+') {
        snprintf(out, size, "%02Xh", (unsigned)(base + strtoul(v + 1, NULL, 16)));
        return;
    }
    size_t o = 0;
    for (; *v && o + 3 < size; v++) {
        if (*v == '#') {
            if (n) o += (size_t)snprintf(out + o, size - o, "%d", n + 1);
        } else {
            out[o++] = *v;
        }
    }
    out[o] = 0;
}

bool cards_add(const char *which, const char *base_text) {
    char type[24];
    int n;
    int i = find_card(which, &n, type, sizeof(type));
    if (i < 0) {
        printf("no such card: 'card list' shows the cards the DPI can emulate\n");
        return false;
    }
    if (n < 0) {                        // the first piece that is not in DPI.INI yet; else one that is off
        for (int k = 0; k < card_list[i].max && n < 0; k++) if (!in_ini(i, k)) n = k;
        for (int k = 0; k < card_list[i].max && n < 0; k++) if (turned_off(section_of(i, k))) n = k;
    }
    if (n < 0) {
        printf("%s is in DPI.INI already%s ('card remove' first, for a new one)\n", card_list[i].name,
               card_list[i].max > 1 ? ", all its pieces" : "");
        return false;
    }
    const char *sec = section_of(i, n);
    if (in_ini(i, n)) {
        if (!turned_off(sec)) {
            printf("%s is in DPI.INI already [%s]\n", name_of(i, n), sec);
            return false;
        }
        const char *e = cards_enable(sec, true, NULL);
        if (e) {
            printf("%s\n", e);
            return false;
        }
        printf("%s was off in DPI.INI [%s]: on again with its settings; 'dpi restart' starts it\n", name_of(i, n), sec);
        return true;
    }
    uint32_t base = card_list[i].base;
    plan_ports();
    if (base_text) {
        if (!card_list[i].base_key) {
            printf("%s has fixed ports (%02Xh)\n", card_list[i].name, card_list[i].base);
            return false;
        }
        char *end;                      // hex as the ports everywhere in the console: 18, 18h
        base = strtoul(base_text, &end, 16);
        if (*end == 'h' || *end == 'H') end++;
        if (end == base_text || *end || base + card_list[i].span > 256) {
            printf("base %s: a port 00h-FFh (hex)\n", base_text);
            return false;
        }
    } else if (card_list[i].step) {     // the first free base from the default on
        uint32_t b = card_list[i].base;
        for (int k = 0; k < 64; k++) {
            if (b >= card_list[i].base_min && b <= card_list[i].base_max && taken_port(b, card_list[i].span) < 0 &&
                !planned(b, card_list[i].span)) {
                break;
            }
            b += card_list[i].step;
            if (b > card_list[i].base_max) b = card_list[i].base_min;
        }
        base = b;
    }
    int p = taken_port(base, card_list[i].span);
    if (p < 0 && card_list[i].span2) p = taken_port(card_list[i].base2, card_list[i].span2);
    if (p >= 0) {
        const char *o = devio_owner((uint8_t)p);
        printf("port %02Xh is taken by %s%s%s\n", (unsigned)p, o ? o : devio_bench_name((uint8_t)p),
               o ? "" : " ([bench], the rack)", card_list[i].base_key ? ": another base, e.g. 'card add <type> <port>'" : "");
        return false;
    }
    if (planned_on(base, card_list[i].span)) {
        printf("ports %02Xh-%02Xh belong to a card that is on in DPI.INI: another base\n", (unsigned)base,
               (unsigned)(base + card_list[i].span - 1));
        return false;
    }
    planned_off_name = off_there(base, card_list[i].span);
    int pages = (card_list[i].ram + POOL_PAGE - 1u) / POOL_PAGE;
    if (pages && pool_cache_pages() - pages < POOL_CACHE_MIN) {
        printf("no RAM for %s: it needs %u B, the RAM disk cache would fall below %d KB ('mem')\n", card_list[i].name,
               card_list[i].ram, POOL_CACHE_MIN * (int)POOL_PAGE / 1024);
        return false;
    }
    FRESULT fr = ini_set(CONFIG_PATH, sec, "type", type);
    char v[48], k[16], kv[64];
    if (fr == FR_OK && card_list[i].base_key) {
        snprintf(v, sizeof(v), "%02Xh", (unsigned)base);
        fr = ini_set(CONFIG_PATH, sec, card_list[i].base_key, v);
    }
    const char *keys = n && card_list[i].keys2 ? card_list[i].keys2 : card_list[i].keys;
    for (int m = 0; fr == FR_OK && nth_of(keys, m, kv, sizeof(kv)); m++) {
        char *eq = strchr(kv, '=');
        if (!eq) continue;
        snprintf(k, sizeof(k), "%.*s", (int)(eq - kv), kv);
        key_value(eq + 1, n, base, v, sizeof(v));
        fr = ini_set(CONFIG_PATH, sec, k, v);
    }
    if (fr != FR_OK) {
        printf("DPI.INI could not be written (FatFs %d)\n", fr);
        return false;
    }
    config_log("%s %02Xh added to DPI.INI [%s]", type, (unsigned)base, sec);
    if (planned_off_name) {             // FDC-1 and MFC-1A: one or the other
        printf("note: %s (off in DPI.INI) has these ports too: only one of them may be turned on\n", planned_off_name);
    }
    printf("'dpi restart' starts it; its keys: 'config file', the card's page of the docs\n");
    return true;
}

bool cards_remove(const char *which) {
    int n;
    int i = find_card(which, &n, NULL, 0);
    if (n < 0) n = 0;
    if (i < 0 || !in_ini(i, n)) {
        printf("%s is not in DPI.INI ('card list')\n", which);
        return false;
    }
    FRESULT fr = ini_copy(CONFIG_PATH, "0:/DPI/DPI.BAK");
    if (fr == FR_OK) fr = ini_remove_section(CONFIG_PATH, section_of(i, n));
    if (fr != FR_OK) {
        printf("DPI.INI could not be written (FatFs %d)\n", fr);
        return false;
    }
    config_log("%s: [%s] removed from DPI.INI with its settings (the file before: /DPI/DPI.BAK)", name_of(i, n),
               section_of(i, n));
    printf("'dpi restart' takes it off the bus; its images stay on the SD card\n");
    return true;
}

void cards_list_print(void) {
    sh_head("Cards", "the DPI can emulate ('card add <type> [base]', 'card remove <card>', a second piece: 'dsm #2')");
    for (size_t i = 0; i < CARDS; i++) {
        char state[64];
        int o = 0;
        for (int k = 0; k < card_list[i].max; k++) {
            if (!in_ini((int)i, k)) continue;
            o += snprintf(state + o, sizeof(state) - (size_t)o, "%s%s%02Xh %s", o ? ", " : "", k ? "#2 " : "",
                          port_of((int)i, k), turned_off(section_of((int)i, k)) ? "off" : "on");
        }
        if (!o) snprintf(state, sizeof(state), "-");
        sh_line(card_list[i].name, "%-9s %s (%s%s)", state, card_list[i].what, card_list[i].types,
                card_list[i].max > 1 ? ", 2 pieces" : "");
    }
}

size_t cards_catalog_json(char *buf, size_t size) {
    size_t n = (size_t)snprintf(buf, size, "{\"cache_kb\":%d,\"min_kb\":%d,\"cards\":[",
                                pool_cache_pages() * (int)POOL_PAGE / 1024, POOL_CACHE_MIN * (int)POOL_PAGE / 1024);
    for (size_t i = 0; i < CARDS && n < size; i++) {
        int count = 0, free_n = -1;
        for (int k = 0; k < card_list[i].max; k++) {
            if (in_ini((int)i, k)) count++;
            else if (free_n < 0) free_n = k;
        }
        const char *st = !count ? "none" : turned_off(section_of((int)i, 0)) ? "off" : "on";
        n += (size_t)snprintf(buf + n, size - n,
                              "%s{\"name\":\"%s\",\"section\":\"%s\",\"alias\":\"%s\",\"types\":\"%s\",\"what\":\"%s\","
                              "\"base\":%u,\"fixed\":%s,\"span\":%u,\"port\":%u,\"state\":\"%s\",\"ram\":%u,"
                              "\"max\":%u,\"count\":%d}",
                              i ? "," : "", card_list[i].name, card_list[i].section, card_list[i].alias, card_list[i].types,
                              card_list[i].what, card_list[i].base, card_list[i].base_key ? "false" : "true",
                              card_list[i].span, port_of((int)i, 0), st, card_list[i].ram, card_list[i].max, count);
    }
    if (n < size) n += (size_t)snprintf(buf + n, size - n, "]}");
    return n < size ? n : 0;
}

// bm_begin_retry (bm.h): the Z80 does not give the bus while it waits in WAIT for core 0
void cards_serve_waits(void) {
    ramdisk_poll();
    rpd1_poll();
}

void cards_poll(void) {
#if defined(DPI_BOARD_DPI1)
    fdc_poll();
#endif
    if (pmd_on) pmd32_poll();
    ide1_poll();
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
#if defined(DPI_BOARD_DPI1)
    fdc_reset();
#endif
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
#if defined(DPI_BOARD_DPI1)
    fdc_print();
#endif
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
    filecopy_sd_leaving();              // a copy on the card closes its files and drops its half file
    ftpd_sd_leaving();                  // FTP transfers stopped, their files closed
    if (pmd_on) pmd32_sd_leaving();
    ide1_sd_leaving();
    tape_sd_leaving();
    ramdisk_sd_leaving();
    rpd1_sd_leaving();
    zrdhw_sd_leaving();
    printer_sd_leaving();
    rdhex_sd_leaving();
#if defined(DPI_BOARD_DPI1)
    fdc_sd_leaving();
#endif
    sd_health_wear_save();              // after the others: their last writes count too
}

void dpi_sd_back(void) {
    if (pmd_on) pmd32_sd_back();
    ide1_sd_back();
    tape_sd_back();
    ramdisk_sd_back();
    rpd1_sd_back();
#if defined(DPI_BOARD_DPI1)
    fdc_sd_back();
#endif
}
