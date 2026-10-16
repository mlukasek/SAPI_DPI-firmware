// The web pages of the DPI (2026-10-16): the page itself (firmware/web/index.html, gzip, from tools/web_embed.py)
// and a small JSON API under /api/v1 for it. The page shows what the console shows: a "view" is a console command
// (cards, disk, wifi, ...) whose sh_head/sh_line blocks come as JSON (shell_capture), a "cmd" is any command line,
// its text as the answer. So the web needs no code of its own in the cards.
//
//   GET  /                       the page
//   GET  /api/v1/status          the overview: SAPI, DPI, time, Wi-Fi, SD card, USB, the cards
//   GET  /api/v1/view?cmd=X      blocks of a read-only console command (detail=1: as after 'expert')
//   GET  /api/v1/ports           the port map
//   GET  /api/v1/files?dir=/X    a directory of the SD card (never SECRET.INI)
//   POST /api/v1/cmd             a command line (body), the output as text (expert=1: as after 'expert',
//                                color=1: with the ANSI colours of the console)
//
// Every /api call needs the header X-DPI: 1 (a page of another site can not send it without asking first, so it
// can not reset SAPI through the browser of somebody in the network) and, when /DPI/SECRET.INI has [web] password,
// X-Password.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "ff.h"
#include "web.h"
#include "shell.h"
#include "config.h"
#include "devio.h"
#include "dpi_bus.h"
#include "wifi.h"
#include "usb.h"
#include "sdhealth.h"
#include "systime.h"
#include "telnet.h"
#include "commands.h"
#include "repo.h"
#include "web_api.h"

extern const unsigned char web_index_gz[];
extern const unsigned int web_index_gz_len;

// ---- JSON into a buffer ----

typedef struct {
    char *b;
    size_t n, size;
} jb_t;

static void jb_raw(jb_t *j, const char *s) {
    size_t l = strlen(s);
    if (j->n + l >= j->size) l = j->size - 1 - j->n;
    memcpy(j->b + j->n, s, l);
    j->n += l;
    j->b[j->n] = 0;
}

static void jb_fmt(jb_t *j, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(j->b + j->n, j->size - j->n, fmt, ap);
    va_end(ap);
    if (r > 0) j->n += (size_t)r < j->size - j->n ? (size_t)r : j->size - 1 - j->n;
}

static void jb_str(jb_t *j, const char *s) {
    jb_raw(j, "\"");
    char e[8];
    for (; s && *s && j->n + 8 < j->size; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            e[0] = '\\';
            e[1] = (char)c;
            e[2] = 0;
            jb_raw(j, e);
        } else if (c < 0x20) {
            snprintf(e, sizeof(e), "\\u%04x", c);
            jb_raw(j, e);
        } else {
            e[0] = (char)c;
            e[1] = 0;
            jb_raw(j, e);
        }
    }
    jb_raw(j, "\"");
}

static void jb_kv(jb_t *j, const char *k, const char *v) {      // "k":"v",
    jb_str(j, k);
    jb_raw(j, ":");
    jb_str(j, v);
}

// ---- /api/v1/status ----

static void status(jb_t *j) {
    static const char *const wifi_names[] = {"starting", "starting", "connecting", "connected", "not connected",
                                             "error", "none"};
    uint32_t up = to_ms_since_boot(get_absolute_time()) / 1000;
    jb_fmt(j, "{\"fw\":\"%d.%d\",\"build\":\"%s %s\",\"up\":%lu,\"mhz\":%lu,", DPI_VERSION_MAJOR, DPI_VERSION_MINOR,
           __DATE__, __TIME__, (unsigned long)up, (unsigned long)(clock_get_hz(clk_sys) / 1000000));
    jb_fmt(j, "\"sapi\":%s,", dpi_bus_sapi_running() ? "true" : "false");
    uint32_t sec, us;
    systime_local(&sec, &us);
    int y, mo, d;
    systime_civil_from_days((int32_t)(sec / 86400), &y, &mo, &d);
    char t[32];
    snprintf(t, sizeof(t), "%04d-%02d-%02d %02lu:%02lu:%02lu", y, mo, d, (unsigned long)(sec / 3600 % 24),
             (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    jb_kv(j, "time", t);
    jb_raw(j, ",");
    jb_kv(j, "time_src", systime_source_name(systime_source()));
    uint8_t ws = wifi_state();
    jb_raw(j, ",\"wifi\":{");
    jb_kv(j, "state", ws <= WIFI_NOT_SUPPORTED ? wifi_names[ws] : "?");
    jb_raw(j, ",");
    jb_kv(j, "ssid", wifi_ssid());
    jb_raw(j, ",");
    jb_kv(j, "ip", wifi_ip());
    jb_raw(j, ",");
    jb_kv(j, "host", wifi_host());
    jb_fmt(j, ",\"rssi\":%d},", wifi_rssi());
    bool mounted = commands_sd_mounted(), on_pc = usb_disk_state() == USB_DISK_PC;
    jb_fmt(j, "\"sd\":{\"mounted\":%s,\"on_pc\":%s,\"trouble\":%s,\"errors\":%lu", mounted ? "true" : "false",
           on_pc ? "true" : "false", sd_health_trouble() ? "true" : "false", (unsigned long)sd_health_errors());
    sd_volume_t v;
    if (mounted && !on_pc && !sd_health_trouble() && sd_volume(&v, false)) {
        jb_raw(j, ",");
        jb_kv(j, "label", v.label);
        jb_raw(j, ",");
        jb_kv(j, "type", v.type);
        jb_fmt(j, ",\"size\":%llu", (unsigned long long)v.size);
        if (v.free != UINT64_MAX) jb_fmt(j, ",\"free\":%llu", (unsigned long long)v.free);
    }
    jb_raw(j, "},\"usb\":{");
    jb_fmt(j, "\"pc\":%s,\"port2_open\":%s,", usb_pc() ? "true" : "false", usb_serial_connected() ? "true" : "false");
    jb_kv(j, "port2", usb_serial_what() ? usb_serial_what() : "");
    jb_fmt(j, "},\"telnet\":%u,\"telnet_in\":%s,\"password\":%s,\"cards\":[", telnet_port(),
           telnet_connected() ? "true" : "false", config_password_set() ? "true" : "false");
    const char *name[24];
    uint8_t first[24];
    int n = devio_cards(name, first, 24);
    for (int i = 0; i < n; i++) {
        jb_raw(j, i ? ",{" : "{");
        jb_kv(j, "name", name[i]);
        jb_fmt(j, ",\"port\":%u}", first[i]);
    }
    jb_raw(j, "]}");
}

// ---- /api/v1/files ----

static bool hidden(const char *dir, const char *name) {
    bool root = !strcmp(dir, "/") || !dir[0];
    return (!strcasecmp(dir, "/DPI") && !strcasecmp(name, "SECRET.INI")) || (root && !strcasecmp(name, "DPI.INI"));
}

static int files(jb_t *j, const char *dir) {
    if (strstr(dir, "..") || dir[0] != '/' || strlen(dir) > 80) return 400;
    if (usb_disk_state() == USB_DISK_PC) return 503;
    static char path[96];
    snprintf(path, sizeof(path), "0:%s", dir);
    static DIR dp;
    static FILINFO fi;
    if (f_opendir(&dp, path) != FR_OK) return 404;
    jb_raw(j, "{");
    jb_kv(j, "dir", dir);
    jb_raw(j, ",\"files\":[");
    bool first = true;
    while (f_readdir(&dp, &fi) == FR_OK && fi.fname[0] && j->n + 200 < j->size) {
        if (fi.fattrib & (AM_HID | AM_SYS) || hidden(dir, fi.fname)) continue;
        jb_raw(j, first ? "{" : ",{");
        first = false;
        jb_kv(j, "n", fi.fname);
        jb_fmt(j, ",\"s\":%lu,\"d\":%d}", (unsigned long)fi.fsize, (fi.fattrib & AM_DIR) ? 1 : 0);
    }
    f_closedir(&dp);
    jb_raw(j, "]}");
    return 200;
}

// ---- the requests ----

// console commands a GET may run: they only show
static const char *const views[] = {"status", "cards", "ports", "bench", "disk", "tape", "ramdisk", "time", "wifi",
                                    "net", "sd", "config", "usb", "sapi", "dpi"};

static bool is_view(const char *cmd) {
    for (size_t i = 0; i < sizeof(views) / sizeof(views[0]); i++) {
        if (!strcmp(cmd, views[i])) return true;
    }
    return false;
}

static void json(web_resp_t *r, int status, char *buf, size_t n) {
    r->status = status;
    r->type = "application/json";
    r->body = buf;
    r->len = n;
}

static void handler(const web_req_t *q, web_resp_t *r, char *buf, size_t size) {
    jb_t j = {buf, 0, size};
    buf[0] = 0;
    bool get = !strcmp(q->method, "GET"), post = !strcmp(q->method, "POST");
    if (get && (!strcmp(q->path, "/") || !strcmp(q->path, "/index.html"))) {
        r->status = 200;
        r->type = "text/html; charset=utf-8";
        r->body = web_index_gz;
        r->len = web_index_gz_len;
        r->gzip = true;
        return;
    }
    if (strncmp(q->path, "/api/", 5)) return;                   // 404
    if (!q->x_dpi) {
        jb_raw(&j, "{\"error\":\"X-DPI header missing\"}");
        json(r, 403, buf, j.n);
        return;
    }
    if (!config_password_ok(q->password)) {
        jb_raw(&j, "{\"error\":\"password\"}");
        json(r, 401, buf, j.n);
        return;
    }
    char arg[160];
    if (get && !strcmp(q->path, "/api/v1/status")) {
        status(&j);
        json(r, 200, buf, j.n);
    } else if (get && !strcmp(q->path, "/api/v1/view")) {
        web_query(q->query, "cmd", arg, sizeof(arg));
        if (!is_view(arg)) {
            jb_raw(&j, "{\"error\":\"not a view\"}");
            json(r, 400, buf, j.n);
            return;
        }
        char d[4];
        bool detail = web_query(q->query, "detail", d, sizeof(d)) && d[0] == '1';
        json(r, 200, buf, shell_capture(arg, detail, true, false, buf, size));
    } else if (get && !strcmp(q->path, "/api/v1/ports")) {
        json(r, 200, buf, devio_ports_json(buf, size));
    } else if (get && !strcmp(q->path, "/api/v1/files")) {
        if (!web_query(q->query, "dir", arg, sizeof(arg))) snprintf(arg, sizeof(arg), "/");
        int st = files(&j, arg);
        if (st != 200) {
            j.n = 0;
            jb_fmt(&j, "{\"error\":\"%s\"}", st == 503 ? "the SD card is on the PC" : st == 404 ? "no such directory"
                                                                                                 : "bad directory");
        }
        json(r, st, buf, j.n);
    } else if (post && !strcmp(q->path, "/api/v1/cmd")) {
        static char line[256];
        size_t n = q->body_len < sizeof(line) - 1 ? q->body_len : sizeof(line) - 1;
        memcpy(line, q->body, n);
        line[n] = 0;
        char *nl = strpbrk(line, "\r\n");                       // one line
        if (nl) *nl = 0;
        char e[4];
        bool expert = web_query(q->query, "expert", e, sizeof(e)) && e[0] == '1';
        bool color = web_query(q->query, "color", e, sizeof(e)) && e[0] == '1';
        r->status = 200;
        r->type = "text/plain; charset=utf-8";
        r->body = buf;
        r->len = shell_capture(line, expert, false, color, buf, size);
    } else {
        jb_raw(&j, "{\"error\":\"unknown\"}");
        json(r, 404, buf, j.n);
    }
}

void web_api_init(void) {
    char v[16];
    uint32_t port = 80;
    if (config_get("web", "port", v, sizeof(v)) && v[0] && !config_num(v, 65535, &port)) {
        config_log("DPI.INI [web] port=%s: a port or 0, 80 kept", v);
        port = 80;
    }
    if (!port) return;
    if (!web_init((uint16_t)port, handler)) config_log("web: port %lu could not be opened", (unsigned long)port);
}
