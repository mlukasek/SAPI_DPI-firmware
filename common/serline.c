// The PC side of an emulated serial line, see serline.h. Core 0.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "config.h"
#include "usb.h"
#include "shell.h"
#include "serline.h"

static serline_t *lines[6];             // for 'lines'
static int n_lines;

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

bool serline_connected(serline_t *l) {
    return (l->usb && usb_serial_connected()) || (l->tcp && tcpser_connected(l->tcp));
}

void serline_write(serline_t *l, uint8_t b) {
    if (l->usb) usb_serial_write(b);
    if (l->tcp) tcpser_write(l->tcp, b);
}

int serline_read(serline_t *l) {
    int b = l->tcp ? tcpser_read(l->tcp) : -1;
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
        o += (size_t)snprintf(b + o, n - o, "%s %u (%s%s)", l->telnet ? "telnet" : "raw TCP", l->tcp_port,
                              peer[0] ? "connected " : "nobody", peer);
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
