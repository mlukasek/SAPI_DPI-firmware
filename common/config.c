// Configuration of the DPI on the SD card, see config.h (step 15, docs/konfigurace.md).

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/structs/powman.h"
#include "hardware/watchdog.h"
#include "ff.h"
#include "ini.h"
#include "config.h"
#include "board.h"
#include "shell.h"
#include "usb.h"
#include "systime.h"

#define OLD_SECRET  "0:/DPI.INI"            // step 12 kept the Wi-Fi password here
#define LOG_OLD     "0:/DPI/LOG.OLD"
#define LOG_MAX     262144u                 // then LOG.TXT becomes LOG.OLD and a new one starts (both ~5000 lines;
                                            // 64 KB until 2026-11-18, too little for a night of Wi-Fi events)
#define LOG_TAIL    12288u                  // 'config log' shows the end of it (~120 lines), 'config log all' all

dpi_config_t dpi_config = {
    .dram = false,
    .ecmon_menu = true,
    .led = CONFIG_LED_STATUS,
    .repo_enable = true,
    .repo_port = 0xB0,
    .relay_host = "api.mzpico.com",
    .relay_port = 80,
    .relay_ws = true,
};

static bool have_sd;

// Written when /DPI/DPI.INI is missing. Every key with its default, so the file shows what can be set.
static const char default_ini[] =
    "; " DPI_BOARD_NAME " configuration (SAPI_DPI-firmware docs/konfigurace.md). A missing key takes its default.\r\n"
    "; Wi-Fi belongs to /DPI/SECRET.INI (hidden from the Repository API):  [wifi]  ssid=...  password=\"...\"\r\n"
    ";   more networks: ssid0=...  password0=\"...\"  up to ssid9; tried after ssid, the first that connects stays\r\n"
    "\r\n"
    "[bus]\r\n"
    "dram=0                  ; 1 = DRAM refreshed by the Z80 in the rack (RAM-1, RAM-1Z): short WAIT only\r\n"
    "ecmon_menu=1            ; DPI-1: SAPI switched on, ECMON shows its menu (its signature at F792h cleared)\r\n"
    "led=status              ; DPI-1 LED: status (Wi-Fi on, connecting blinks, a problem blinks fast) | wifi | sapi | off\r\n"
    "\r\n"
    "[repo]                  ; Repository API (Unicard)\r\n"
    "enable=1\r\n"
    "port=B0h                ; command/status port, data on port+1\r\n"
    "\r\n"
    "[net]\r\n"
    "relay=api.mzpico.com:80 ; NET A0h-A9h, game relay (BomberNet, MZPico)\r\n"
    "transport=ws            ; ws = WebSocket (MZPico) | tcp = JSON lines (BomberNet relay.py, port 8766)\r\n"
    "tcp_default=            ; a.b.c.d:port, TCPOPEN target until the Z80 sets one (empty: 0.0.0.0:0)\r\n"
    "\r\n"
    "[time]                  ; system time: RTC card, Unicard GETTIME, file times\r\n"
    "ntp=pool.ntp.org        ; off = no NTP\r\n"
    "tz=CET-1CEST,M3.5.0,M10.5.0/3   ; POSIX time zone (Czech time with summer time)\r\n"
    "\r\n"
    "; Emulated cards: [card.dpp], [card.ide], [pmd32], [card.dsm], [card.zrd], [card.rtc], [card.rpd],\r\n"
    ";                 [card.rtc1], [card.dsp] (docs/karty/)\r\n";

// ---- the log ----

void config_log(const char *fmt, ...) {
    static char line[192];                  // static: the core 0 stack is small
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    printf("[config] %s\n", line);
    if (!have_sd) return;
    static FIL f;
    FILINFO fi;
    if (f_stat(LOG_PATH, &fi) == FR_OK && fi.fsize > LOG_MAX) {
        f_unlink(LOG_OLD);
        f_rename(LOG_PATH, LOG_OLD);
    }
    if (f_open(&f, LOG_PATH, FA_WRITE | FA_OPEN_APPEND) != FR_OK) return;
    static char out[248];
    uint32_t s = to_ms_since_boot(get_absolute_time()) / 1000;  // seconds since the start of the DPI
    int n;
    if (systime_source() != SYSTIME_NONE) {     // and the local date and time once a source has set the clock
        uint32_t sec, us;                       // (2026-11-18: to compare with the log of the Wi-Fi network)
        int y, mo, d;
        systime_local(&sec, &us);
        systime_civil_from_days((int32_t)(sec / 86400u), &y, &mo, &d);
        n = snprintf(out, sizeof(out), "%04d-%02d-%02d %02lu:%02lu:%02lu %5lu s  %s\r\n", y, mo, d,
                     (unsigned long)(sec / 3600u % 24u), (unsigned long)(sec / 60u % 60u), (unsigned long)(sec % 60u),
                     (unsigned long)s, line);
    } else {
        n = snprintf(out, sizeof(out), "%5lu s  %s\r\n", (unsigned long)s, line);
    }
    UINT bw;
    f_write(&f, out, (UINT)n, &bw);
    f_close(&f);
}

// ---- problems ----

static char problems[CONFIG_PROBLEMS][120];
static int n_problems;

void config_problem(const char *fmt, ...) {
    static char line[120];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (n_problems < CONFIG_PROBLEMS) snprintf(problems[n_problems], sizeof(problems[0]), "%s", line);
    n_problems++;
    config_log("%s", line);
}

void config_problem_drop(const char *prefix) {
    size_t len = strlen(prefix);
    int kept = 0, stored = n_problems < CONFIG_PROBLEMS ? n_problems : CONFIG_PROBLEMS;
    for (int i = 0; i < stored; i++) {
        if (!strncmp(problems[i], prefix, len)) continue;
        if (kept != i) memcpy(problems[kept], problems[i], sizeof(problems[0]));
        kept++;
    }
    n_problems -= stored - kept;
}

int config_problems(void) {
    return n_problems;
}

const char *config_problem_text(int i) {
    return i >= 0 && i < n_problems && i < CONFIG_PROBLEMS ? problems[i] : NULL;
}

static struct {
    uint16_t port;
    const char *who;
} tcp_users[12];

bool config_tcp_port(uint16_t port, const char *who) {
    size_t i;
    for (i = 0; i < sizeof(tcp_users) / sizeof(tcp_users[0]) && tcp_users[i].port; i++) {
        if (tcp_users[i].port == port) {
            config_problem("TCP port %u: %s is off, %s has the port", port, who, tcp_users[i].who);
            return false;
        }
    }
    if (i < sizeof(tcp_users) / sizeof(tcp_users[0])) {
        tcp_users[i].port = port;
        tcp_users[i].who = who;
    }
    return true;
}

// why the DPI started. A restart by the watchdog (dpi restart, picotool, the Debug Probe) does not reach POWMAN
// CHIP_RESET, which keeps the bits of the last chip reset (2026-10-17: POR still set after watchdog_reboot), so
// the watchdog's own reason first.
static const char *start_reason(void) {
    if (watchdog_caused_reboot()) return "restart: dpi restart or new firmware (picotool)";
    uint32_t r = powman_hw->chip_reset;
    if (r & POWMAN_CHIP_RESET_HAD_POR_BITS) return "power on (SAPI switched on), or the debug probe";
    if (r & POWMAN_CHIP_RESET_HAD_BOR_BITS) return "brown-out: the 3.3 V dropped";
    if (r & POWMAN_CHIP_RESET_HAD_RUN_LOW_BITS) return "the RUN pin";
    if (r & POWMAN_CHIP_RESET_HAD_GLITCH_DETECT_BITS) return "glitch detector";
    if (r & POWMAN_CHIP_RESET_HAD_DP_RESET_REQ_BITS) return "debug probe";
    if (r & POWMAN_CHIP_RESET_HAD_RESCUE_BITS) return "rescue";
    if (r & POWMAN_CHIP_RESET_HAD_HZD_SYS_RESET_REQ_BITS) return "reset request (debugger, picotool)";
    return "?";
}

// ---- values ----

// the value of [section] key without an inline comment (" ; ..." or " # ..."); false if the key is missing
bool config_get(const char *section, const char *key, char *out, size_t size) {
    if (!ini_get(CONFIG_PATH, section, key, out, size)) return false;
    ini_strip_comment(out);
    return true;
}

static bool parse_bool(const char *v, bool *out) {
    static const char *const yes[] = {"1", "yes", "on", "true"}, *const no[] = {"0", "no", "off", "false"};
    for (int i = 0; i < 4; i++) {
        if (strcasecmp(v, yes[i]) == 0) { *out = true; return true; }
        if (strcasecmp(v, no[i]) == 0) { *out = false; return true; }
    }
    return false;
}

// a number: B0h, 0xB0 or $B0 is hex, digits alone are decimal
bool config_num(const char *v, uint32_t max, uint32_t *out) {
    char *end;
    unsigned long x;
    size_t n = strlen(v);
    if (n == 0) return false;
    if (v[0] == '$') {
        x = strtoul(v + 1, &end, 16);
    } else if (n > 1 && (v[n - 1] == 'h' || v[n - 1] == 'H')) {
        x = strtoul(v, &end, 16);
        if (end == v + n - 1) end++;
    } else {
        x = strtoul(v, &end, 0);            // 0x.. hex, else decimal
    }
    if (*end || end == v || x > max) return false;
    *out = (uint32_t)x;
    return true;
}

static bool parse_ip(const char *v, uint8_t ip[4]) {
    unsigned a, b, c, d;
    char rest;
    if (sscanf(v, "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest) != 4 || a > 255 || b > 255 || c > 255 || d > 255) {
        return false;
    }
    ip[0] = (uint8_t)a; ip[1] = (uint8_t)b; ip[2] = (uint8_t)c; ip[3] = (uint8_t)d;
    return true;
}

static void bad(const char *section, const char *key, const char *value, const char *why) {
    config_problem("DPI.INI [%s] %s=%s: %s, default kept", section, key, value, why);
}

static void read_values(void) {
    static char v[80];
    bool b;
    uint32_t n;
    dpi_config_t *c = &dpi_config;

    if (config_get("bus", "dram", v, sizeof(v))) {
        if (parse_bool(v, &b)) c->dram = b; else bad("bus", "dram", v, "not 0/1");
    }
    if (config_get("bus", "ecmon_menu", v, sizeof(v))) {
        if (parse_bool(v, &b)) c->ecmon_menu = b; else bad("bus", "ecmon_menu", v, "not 0/1");
    }
    if (config_get("bus", "led", v, sizeof(v)) && v[0]) {
        static const char *const leds[] = {"status", "wifi", "sapi", "off"};
        size_t i = 0;
        while (i < 4 && strcasecmp(v, leds[i])) i++;
        if (i < 4) c->led = (uint8_t)i; else bad("bus", "led", v, "status, wifi, sapi or off");
    }
    if (config_get("repo", "enable", v, sizeof(v))) {
        if (parse_bool(v, &b)) c->repo_enable = b; else bad("repo", "enable", v, "not 0/1");
    }
    if (config_get("repo", "port", v, sizeof(v))) {
        if (config_num(v, 0xFE, &n)) c->repo_port = (uint8_t)n; else bad("repo", "port", v, "not a port 00h-FEh");
    }
    bool ws = c->relay_ws;
    if (config_get("net", "transport", v, sizeof(v))) {
        if (strcasecmp(v, "ws") == 0) ws = true;
        else if (strcasecmp(v, "tcp") == 0) ws = false;
        else bad("net", "transport", v, "not ws or tcp");
    }
    if (ws != c->relay_ws) {
        c->relay_ws = ws;
        c->relay_port = ws ? 80 : 8766;     // the usual port of the transport, unless relay= gives one
    }
    if (config_get("net", "relay", v, sizeof(v)) && v[0]) {
        char *colon = strrchr(v, ':');
        n = c->relay_port;
        if (colon) *colon = 0;
        if ((colon && (!config_num(colon + 1, 65535, &n) || n == 0)) || !v[0] || strlen(v) >= sizeof(c->relay_host)) {
            if (colon) *colon = ':';
            bad("net", "relay", v, "not host[:port]");
        } else {
            strcpy(c->relay_host, v);
            c->relay_port = (uint16_t)n;
        }
    }
    if (config_get("net", "tcp_default", v, sizeof(v)) && v[0]) {
        char *colon = strrchr(v, ':');
        uint8_t ip[4];
        if (colon) *colon = 0;
        if (!colon || !parse_ip(v, ip) || !config_num(colon + 1, 65535, &n)) {
            if (colon) *colon = ':';
            bad("net", "tcp_default", v, "not a.b.c.d:port");
        } else {
            memcpy(c->tcp_ip, ip, 4);
            c->tcp_port = (uint16_t)n;
        }
    }
}

// ---- start ----

// Placeholders written by the 'fixture' command of step 13d (to test the hiding): no settings, no secret in them
static const char placeholder_secret[] = "; placeholder - put the real one here with tools/sdput.py\r\n";
static const char placeholder_ini[] = "; DPI configuration (step 15)\r\n";

// Is the file exactly this text? Only a file of the same size is read (a real SECRET.INI is never read here).
static bool file_is(const char *path, const char *text) {
    FILINFO fi;
    size_t n = strlen(text);
    if (f_stat(path, &fi) != FR_OK || fi.fsize != n) return false;
    static FIL f;
    static char buf[64];
    UINT br = 0;
    if (n > sizeof(buf) || f_open(&f, path, FA_READ) != FR_OK) return false;
    f_read(&f, buf, (UINT)n, &br);
    f_close(&f);
    bool same = br == n && memcmp(buf, text, n) == 0;
    memset(buf, 0, sizeof(buf));
    return same;
}

// step 12 kept the Wi-Fi password in /DPI.INI: rename it to /DPI/SECRET.INI (the content is not read)
static void move_old_secret(void) {
    FILINFO fi;
    if (f_stat(OLD_SECRET, &fi) != FR_OK) return;
    if (file_is(SECRET_INI, placeholder_secret)) {
        f_unlink(SECRET_INI);
        config_log("removed the placeholder /DPI/SECRET.INI of step 13d");
    }
    if (f_stat(SECRET_INI, &fi) == FR_OK) {
        config_log("/DPI.INI left in place: /DPI/SECRET.INI exists already (delete /DPI.INI on the PC)");
        return;
    }
    FRESULT fr = f_rename(OLD_SECRET, SECRET_INI);
    if (fr == FR_OK) config_log("moved /DPI.INI to /DPI/SECRET.INI");
    else config_log("moving /DPI.INI to /DPI/SECRET.INI failed (FatFs %d)", fr);
}

static void create_default(void) {
    static FIL f;
    if (file_is(CONFIG_PATH, placeholder_ini)) {
        f_unlink(CONFIG_PATH);              // the placeholder of step 13d: replaced by the defaults
    }
    if (f_open(&f, CONFIG_PATH, FA_WRITE | FA_CREATE_NEW) != FR_OK) return;    // exists (or no card)
    UINT bw;
    FRESULT fr = f_write(&f, default_ini, sizeof(default_ini) - 1, &bw);
    f_close(&f);
    config_log(fr == FR_OK ? "created /DPI/DPI.INI with the defaults" : "writing /DPI/DPI.INI failed");
}

bool config_load(bool sd) {
    have_sd = sd;
    if (!sd) return false;
    FRESULT fr = f_mkdir("0:/DPI");
    if (fr != FR_OK && fr != FR_EXIST) {
        have_sd = false;                    // the log could not be written either
        printf("[config] /DPI: FatFs %d\n", fr);
        return false;
    }
    config_log("start (%s)", start_reason());
    f_mkdir("0:/DPI/UPDATE");           // the web, FTP and MCP put a new firmware here (fwupdate.h); FR_EXIST is fine
    move_old_secret();
    create_default();
    read_values();
    return true;
}

void config_print(void) {
    const dpi_config_t *c = &dpi_config;
    FILINFO fi;
    sh_head("configuration", "%s", have_sd ? CONFIG_PATH + 2 : "no SD card: the defaults");
    static const char *const leds[] = {"status", "wifi", "sapi", "off"};
    sh_line("[bus]", "dram=%u ecmon_menu=%u led=%s", c->dram, c->ecmon_menu, leds[c->led & 3]);
    sh_line("[repo]", "enable=%u port=%02Xh", c->repo_enable, c->repo_port);
    sh_line("[net]", "relay=%s:%u transport=%s tcp_default=%u.%u.%u.%u:%u", c->relay_host, c->relay_port,
            c->relay_ws ? "ws" : "tcp", c->tcp_ip[0], c->tcp_ip[1], c->tcp_ip[2], c->tcp_ip[3], c->tcp_port);
    // not just "missing" for every error: 2026-10-19 the heap was too small for the long name buffers of FatFs
    // (FR_NOT_ENOUGH_CORE), SECRET.INI could not be read and this said "missing"
    FRESULT fs = have_sd ? f_stat(SECRET_INI, &fi) : FR_NOT_READY;
    char why[24];
    snprintf(why, sizeof(why), "not readable (FatFs %d)", fs);
    sh_line("secrets", "/DPI/SECRET.INI %s%s", fs == FR_OK ? "present" : fs == FR_NO_FILE || fs == FR_NO_PATH || !have_sd
            ? "missing" : why, have_sd && f_stat(OLD_SECRET, &fi) == FR_OK ? ", the old /DPI.INI still there" : "");
}

// ---- Repository API: GETCONFIG 92h, SETCONFIG 99h (MZPico extensions), called by repo_fs on core 0 ----

// record n of [section] in /DPI/DPI.INI: key (15 chars + 0) and value (63 chars + 0), 80 bytes as MZPico.
// /DPI/SECRET.INI is never read here.
bool repo_config_record(const char *section, unsigned n, uint8_t rec[80]) {
    static char key[16], val[64];
    memset(rec, 0, 80);
    if (!have_sd || !ini_nth(CONFIG_PATH, section, n, key, sizeof(key), val, sizeof(val))) return false;
    memcpy(rec, key, strlen(key));
    memcpy(rec + 16, val, strlen(val));
    return true;
}

// A key of DPI.INI written: an empty value deletes it. Returns the FatFs result; FR_INVALID_NAME for a section or key
// that would break the file. SETCONFIG of the Repository API applies at the next start (as MZPico), lines set at once.
static int set_key(const char *section, const char *key, const char *value, const char *what, const char *done) {
    if (!have_sd) return FR_NOT_READY;
    if (!*section || !*key || strpbrk(section, "[]\r\n") || strpbrk(key, "=;#[\r\n") || strpbrk(value, "\r\n") ||
        key[0] == ' ' || strlen(section) > 32 || strlen(key) > 15 || strlen(value) > 63) {
        return FR_INVALID_NAME;
    }
    FRESULT fr = ini_set(CONFIG_PATH, section, key, value);
    config_log("%s [%s] %s=%s: %s", what, section, key, value, fr == FR_OK ? done : "failed");
    return fr;
}

int repo_config_set(const char *section, const char *key, const char *value) {
    return set_key(section, key, value, "SETCONFIG", "saved, applies at the next start");
}

int config_set_later(const char *section, const char *key, const char *value, const char *who) {
    return set_key(section, key, value, who, "saved, applies at the next start");
}

int config_set_now(const char *section, const char *key, const char *value) {
    return set_key(section, key, value, "DPI.INI", "applies now and saved");
}

void config_print_file(bool log) {
    config_print_log(log, true);
}

void config_print_log(bool log, bool all) {
    static FIL f;
    static char line[200];
    const char *path = log ? LOG_PATH : CONFIG_PATH;     // never SECRET.INI
    if (!have_sd || f_open(&f, path, FA_READ) != FR_OK) {
        printf("no %s\n", path);
        return;
    }
    if (log && !all && f_size(&f) > LOG_TAIL) {         // the end only, from the next whole line
        f_lseek(&f, f_size(&f) - LOG_TAIL);
        f_gets(line, sizeof(line), &f);
        printf("(the end of %s, 'config log all' shows all %lu KB)\n", path, (unsigned long)(f_size(&f) / 1024u));
    }
    while (f_gets(line, sizeof(line), &f)) {
        line[strcspn(line, "\r\n")] = 0;
        printf("%s\n", line);
    }
    f_close(&f);
}

// ---- the password of the web and telnet ----

// [web] password in /DPI/SECRET.INI. Only a hash stays in memory (FNV-1a 64), the file is read again after a
// minute (not while the SD card is with the PC: the last state is kept).
static uint64_t pw_hash;
static bool pw_set, pw_loaded;
static uint32_t pw_ms;

static uint64_t fnv64(const char *s) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (; *s; s++) h = (h ^ (uint8_t)*s) * 0x100000001b3ull;
    return h;
}

static void pw_load(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (pw_loaded && now - pw_ms < 60000u) return;
    if (pw_loaded && usb_disk_state() == USB_DISK_PC) return;
    static char pw[96];                     // static: the core 0 stack is small; wiped right after use
    bool set = have_sd && ini_get(SECRET_INI, "web", "password", pw, sizeof(pw)) && pw[0];
    pw_hash = set ? fnv64(pw) : 0;
    memset(pw, 0, sizeof(pw));
    pw_set = set;
    pw_loaded = true;
    pw_ms = now;
}

bool config_password_set(void) {
    pw_load();
    return pw_set;
}

bool config_password_ok(const char *given) {
    pw_load();
    return !pw_set || (given && fnv64(given) == pw_hash);
}
