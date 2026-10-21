// The PC side of an emulated serial line, see serline.h. Core 0.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "config.h"
#include "usb.h"
#include "shell.h"
#include "koi8.h"
#include "pool.h"
#include "serline.h"

static serline_t *lines[6];             // for 'lines'
static int n_lines;

// the DPI's own terminal (serline.h)
#define TAP_IN 128
static struct {
    serline_t *line;
    uint8_t *out;                       // POOL_PAGE bytes, lent while the terminal is used
    uint32_t out_n;                     // bytes the card sent since the line was taken; the ring keeps the last page
    uint8_t in[TAP_IN];
    uint16_t in_head, in_tail;
    uint32_t seen_ms, sent_ms;          // the last request of a client, the last byte of the card
} tap;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

static bool tap_here(const serline_t *l) {
    return tap.line == l && tap.out;
}

// one side: usb, telnet:<port>, raw:<port>; false = not one of them
static bool side_value(serline_t *l, const char *section, const char *key, const char *v) {
    uint32_t n;
    if (!strcasecmp(v, "usb")) {
        if (l->usb) return false;
        if (!usb_serial_claim(l->label)) {
            config_problem("DPI.INI [%s] %s=usb: the USB COM port is %s's already", section, key, usb_serial_owner());
            return true;
        }
        usb_serial_describe(l->label);
        usb_serial_start();
        l->usb = true;
        return true;
    }
    const char *colon = strchr(v, ':');
    bool telnet = !strncasecmp(v, "telnet:", 7);
    if (!colon || (!telnet && strncasecmp(v, "raw:", 4)) || l->tcp_port) return false;
    if (!config_num(colon + 1, 65535, &n) || !n) return false;
    l->tcp_port = (uint16_t)n;
    l->telnet = telnet;
    if (!config_tcp_port(l->tcp_port, l->label)) return true;
    l->tcp = tcpser_open(l->tcp_port, telnet);
    if (!l->tcp) config_problem("%s: TCP port %u cannot listen", l->label, l->tcp_port);
    return true;
}

void serline_open(serline_t *l, const char *section, const char *key, const char *value, const char *label) {
    memset(l, 0, sizeof(*l));
    snprintf(l->label, sizeof(l->label), "%s", label);
    if (n_lines < (int)(sizeof(lines) / sizeof(lines[0]))) lines[n_lines++] = l;
    if (!value || !value[0] || !strcasecmp(value, "none")) return;
    static char v[48];
    snprintf(v, sizeof(v), "%s", value);
    char *rest = v;
    for (char *part; (part = strsep(&rest, ",+"));) {
        while (*part == ' ') part++;
        char *end = part + strlen(part);
        while (end > part && end[-1] == ' ') *--end = 0;
        if (!*part) continue;
        if (!side_value(l, section, key, part)) {
            config_problem("DPI.INI [%s] %s=%s: usb, telnet:port, raw:port, none, or usb,telnet:port", section, key,
                           value);
            return;
        }
    }
}

void serline_charset(serline_t *l, const char *section, const char *key, const char *value) {
    l->utf8 = false;
    if (!value || !value[0] || !strcasecmp(value, "koi8") || !strcasecmp(value, "none")) return;
    if (!strcasecmp(value, "utf-8") || !strcasecmp(value, "utf8")) {
        l->utf8 = true;
        if (!l->telnet || !l->tcp_port) {
            config_problem("DPI.INI [%s] %s=%s: only on a telnet side (%s has none)", section, key, value, l->label);
        }
        return;
    }
    config_problem("DPI.INI [%s] %s=%s: utf-8 or none", section, key, value);
}

static bool converts(const serline_t *l) {
    return l->utf8 && l->telnet && l->tcp;
}

bool serline_connected(serline_t *l) {
    return (l->usb && usb_serial_connected()) || (l->tcp && tcpser_connected(l->tcp)) ||
           (tap_here(l) && now_ms() - tap.seen_ms < SERLINE_TAP_IDLE_MS);
}

void serline_write(serline_t *l, uint8_t b) {
    if (tap_here(l)) {
        tap.out[tap.out_n % POOL_PAGE] = b;
        tap.out_n++;
        tap.sent_ms = now_ms();
    }
    if (l->usb) usb_serial_write(b);
    if (!l->tcp) return;
    if (b >= 0x80 && converts(l)) {                     // a KOI-8cs2 letter as UTF-8
        uint8_t in[2] = {b, 0};
        char u[4];
        size_t n = koi8_to_utf8(in, u, sizeof(u));
        for (size_t i = 0; i < n; i++) tcpser_write(l->tcp, (uint8_t)u[i]);
        return;
    }
    tcpser_write(l->tcp, b);
}

// from the terminal: UTF-8 characters collected and given to SAPI as KOI-8cs2
static int read_converted(serline_t *l) {
    if (l->out_i < l->out_n) return l->out[l->out_i++];
    for (;;) {
        int b = tcpser_read(l->tcp);
        if (b < 0) return -1;
        if (b < 0x80) {
            l->in_n = 0;                                // an unfinished character is dropped
            return b;
        }
        if (b >= 0xC0) {                                // the first byte: how many follow
            l->in[0] = (uint8_t)b;
            l->in_n = 1;
            l->in_need = b >= 0xF0 ? 4 : b >= 0xE0 ? 3 : 2;
            continue;
        }
        if (!l->in_n) continue;                         // a stray continuation byte
        l->in[l->in_n++] = (uint8_t)b;
        if (l->in_n < l->in_need) continue;
        char u[5];
        memcpy(u, l->in, l->in_n);
        u[l->in_n] = 0;
        l->in_n = 0;
        l->out_n = (uint8_t)utf8_to_koi8(u, l->out, sizeof(l->out));
        l->out_i = 0;
        if (l->out_n) return l->out[l->out_i++];
    }
}

int serline_read(serline_t *l) {
    int b = -1;
    if (tap_here(l) && tap.in_tail != tap.in_head) return tap.in[tap.in_tail++ % TAP_IN];
    if (l->tcp) b = converts(l) ? read_converted(l) : tcpser_read(l->tcp);
    if (b < 0 && l->usb) b = usb_serial_read();
    return b;
}

void serline_poll(serline_t *l) {
    if (l->tcp) tcpser_poll(l->tcp);
}

void serline_side(serline_t *l, char *b, size_t n) {
    size_t o = 0;
    b[0] = 0;
    if (l->tcp) {
        const char *peer = tcpser_peer(l->tcp);
        o += (size_t)snprintf(b + o, n - o, "%s %u%s (%s%s)", l->telnet ? "telnet" : "raw TCP", l->tcp_port,
                              converts(l) ? " UTF-8" : "", peer[0] ? "connected " : "nobody", peer);
    } else if (l->tcp_port) {
        o += (size_t)snprintf(b + o, n - o, "TCP %u (off)", l->tcp_port);
    }
    if (l->usb && o < n) {
        o += (size_t)snprintf(b + o, n - o, "%sUSB COM port (%s)", o ? ", " : "",
                              usb_serial_connected() ? "open" : usb_pc() ? "closed" : "no PC");
    }
    if (!o) snprintf(b, n, "none");
}

void serline_print_all(void) {
    static char s[96];
    for (int i = 0; i < n_lines; i++) {
        serline_t *l = lines[i];
        bool dcd = serline_connected(l);
        serline_side(l, s, sizeof(s));
        uint32_t since = l->tcp && tcpser_peer(l->tcp)[0] ? tcpser_since(l->tcp) : 0;
        uint32_t min = since ? (to_ms_since_boot(get_absolute_time()) - since) / 60000 : 0;
        char ago[24] = "";
        if (since) snprintf(ago, sizeof(ago), ", %lu min", (unsigned long)min);
        sh_line(l->label, "%s%s, DCD %s%s%s", s, ago, dcd ? sh_green() : "", dcd ? "active (a terminal)" : "inactive",
                dcd ? sh_off() : "");
    }
}

int serline_count(void) {
    return n_lines;
}

serline_t *serline_get(int i) {
    return i >= 0 && i < n_lines ? lines[i] : NULL;
}

// ---- the DPI's own terminal ----

const char *serline_tap(serline_t *l) {
    if (!l) return "no such line";
    if (!tap.out) {
        tap.out = pool_lend("terminal", POOL_PAGE);
        if (!tap.out) return "no RAM now (the RAM disk cache is at its minimum)";
        tap.line = NULL;
    }
    if (tap.line != l) {                // another line: its own ring and keys
        tap.line = l;
        tap.out_n = 0;
        tap.in_head = tap.in_tail = 0;
        tap.sent_ms = now_ms();
    }
    tap.seen_ms = now_ms();
    return NULL;
}

serline_t *serline_tapped(void) {
    return tap.out ? tap.line : NULL;
}

uint32_t serline_tap_count(void) {
    return tap.out_n;
}

size_t serline_tap_read(uint32_t *from, uint8_t *out, size_t size, bool *lost) {
    *lost = false;
    tap.seen_ms = now_ms();
    if (!tap.out) return 0;
    if (*from > tap.out_n) *from = tap.out_n;           // a count of another line, or of before a restart
    if (tap.out_n - *from > POOL_PAGE) {
        *lost = true;
        *from = tap.out_n - POOL_PAGE;
    }
    size_t n = 0;
    while (*from != tap.out_n && n < size) out[n++] = tap.out[(*from)++ % POOL_PAGE];
    return n;
}

size_t serline_tap_keys(const uint8_t *b, size_t n) {
    tap.seen_ms = now_ms();
    if (!tap.out) return 0;
    size_t k = 0;
    while (k < n && (uint16_t)(tap.in_head - tap.in_tail) < TAP_IN) tap.in[tap.in_head++ % TAP_IN] = b[k++];
    return k;
}

size_t serline_tap_room(void) {
    return tap.out ? TAP_IN - (uint16_t)(tap.in_head - tap.in_tail) : 0;
}

uint32_t serline_tap_quiet_ms(void) {
    return now_ms() - tap.sent_ms;
}

void serline_tap_poll(void) {
    if (tap.out && now_ms() - tap.seen_ms > 4 * SERLINE_TAP_IDLE_MS) {   // nobody uses it: the page goes back
        pool_return(tap.out);
        tap.out = NULL;
        tap.line = NULL;
    }
}
