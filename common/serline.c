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
    // no key: bytes as they are, as a real card (Martin 2026-10-28); DPI.INI of the sample card sets utf-8 on 10h
    if (!value || !value[0] || !strcasecmp(value, "koi8") || !strcasecmp(value, "none") || !strcasecmp(value, "binary")) {
        return;
    }
    if (!strcasecmp(value, "utf-8") || !strcasecmp(value, "utf8")) {
        l->utf8 = true;
        if (!l->telnet || !l->tcp_port) {
            config_problem("DPI.INI [%s] %s=%s: only on a telnet side (%s has none)", section, key, value, l->label);
        }
        return;
    }
    config_problem("DPI.INI [%s] %s=%s: utf-8, binary or none", section, key, value);
}

void serline_xmodem(serline_t *l, const char *section, const char *key, const char *value) {
    l->xm_auto = false;                 // no key: off, as a real card; the sample DPI.INI sets xmodem=1 on 10h
    if (!value || !value[0] || !strcmp(value, "0") || !strcasecmp(value, "off")) return;
    if (!strcmp(value, "1") || !strcasecmp(value, "on")) {
        l->xm_auto = true;
        return;
    }
    config_problem("DPI.INI [%s] %s=%s: 1 or 0, 0 kept", section, key, value);
}

void serline_set_hold_ms(serline_t *l, uint32_t ms) {
    l->hold_ms = (uint16_t)(ms > 2000u ? 2000u : ms);
}

static bool converts(const serline_t *l) {
    return l->utf8 && l->telnet && l->tcp;
}

bool serline_can_convert(const serline_t *l) {
    return l->telnet && l->tcp;
}

bool serline_utf8(const serline_t *l) {
    return converts(l);
}

bool serline_binary(const serline_t *l) {
    return l->xm != 0;
}

#define SOH 0x01
#define STX 0x02
#define EOT 0x04
#define ACK 0x06
#define NAK 0x15
#define CAN 0x18
#define XM_SEND 1                       // SAPI sends the packets
#define XM_RECV 2                       // SAPI receives them

static bool header_start(uint8_t b) {
    return b == SOH || b == STX;
}

static uint32_t hold_ms(const serline_t *l) {
    return l->hold_ms > SERLINE_XM_HOLD_MS ? l->hold_ms : SERLINE_XM_HOLD_MS;
}

static void pkt_begin(serline_pkt_t *p, uint8_t start) {
    p->data = start == STX ? 1024 : 128;
    p->sum = 0;
    p->crc = 0;
    p->chk = 0;
}

static bool pkt_busy(const serline_pkt_t *p) {
    return p->data || p->chk;
}

// one byte of the packet after its header. The check after the data: the arithmetic sum (1 byte) or CRC-16 (2 bytes,
// the high one first); which one by the byte that fits (2026-10-28: the length taken from the receiver's last C or NAK
// was a byte off when that was stale, and the byte after the packet, text, made Tera Term empty its buffer). Only when
// both fit (1 in 256) the receiver's request decides.
static void pkt_byte(serline_pkt_t *p, uint8_t b, bool crc_asked) {
    if (p->data) {
        p->data--;
        p->sum = (uint8_t)(p->sum + b);
        uint16_t c = p->crc ^ (uint16_t)(b << 8);
        for (int i = 0; i < 8; i++) c = c & 0x8000u ? (uint16_t)(c << 1 ^ 0x1021u) : (uint16_t)(c << 1);
        p->crc = c;
        if (!p->data) p->chk = 1;
        return;
    }
    if (p->chk == 1) {
        bool is_sum = b == p->sum, is_crc = b == (uint8_t)(p->crc >> 8);
        p->chk = is_crc && (!is_sum || crc_asked) ? 2 : 0;
        return;
    }
    p->chk = 0;                         // the low byte of CRC: done
}

// to the terminal: a KOI-8cs2 letter as UTF-8
static void put_text(serline_t *l, uint8_t b) {
    if (b < 0x80) {
        tcpser_write(l->tcp, b);
        return;
    }
    uint8_t in[2] = {b, 0};
    char u[4];
    size_t n = koi8_to_utf8(in, u, sizeof(u));
    for (size_t i = 0; i < n; i++) tcpser_write(l->tcp, (uint8_t)u[i]);
}

// a byte to the PC sides: USB as it is, telnet converted unless a transfer runs
static void out_pc(serline_t *l, uint8_t b) {
    if (l->usb) usb_serial_write(b);
    if (!l->tcp) return;
    if (converts(l) && !l->xm) put_text(l, b);
    else tcpser_write(l->tcp, b);
}

static void xm_start(serline_t *l, uint8_t mode) {
    uint32_t now = now_ms();
    if (!l->xm) {
        l->n_bin++;
        l->in_n = 0;                    // an unfinished UTF-8 character is dropped
        l->xm_confirmed = false;
        l->eot = false;
        l->xm_since = now;
    }
    l->xm = mode;
    l->xm_ms = now;
}

static void xm_end(serline_t *l) {
    l->xm = 0;
    memset(&l->po, 0, sizeof(l->po));
    memset(&l->pi, 0, sizeof(l->pi));
    l->eot = false;
}

// a byte from SAPI that does not start a packet header: the protocol only while a transfer runs
static void out_byte(serline_t *l, uint8_t b) {
    if (l->xm == XM_SEND) {
        if (pkt_busy(&l->po)) {
            pkt_byte(&l->po, b, l->pc_crc);
        } else if (b == EOT || b == CAN) {
            if (b == EOT) l->eot = true;
            if (b == CAN) {             // the sender gives up
                out_pc(l, b);
                xm_end(l);
                return;
            }
        } else {
            l->n_dropped++;             // text between the packets
            return;
        }
        l->xm_ms = now_ms();
        out_pc(l, b);
        return;
    }
    if (l->xm == XM_RECV) {
        if (b != ACK && b != NAK && b != CAN) {
            l->n_dropped++;             // text between the answers ("Cekam paket": its C would ask for CRC)
            return;
        }
        if (b == NAK) l->sapi_crc = false;
        l->xm_ms = now_ms();
        out_pc(l, b);
        if (b == ACK && l->eot) xm_end(l);      // the ACK of EOT: done
        return;
    }
    if (b == NAK && l->xm_auto) {       // a receiver on SAPI asks for the first packet
        l->sapi_crc = false;
        xm_start(l, XM_RECV);
    }
    out_pc(l, b);
}

static void wr_flush(serline_t *l) {
    uint8_t w[3];
    int n = l->wr_n;
    memcpy(w, l->wr, sizeof(w));
    l->wr_n = 0;
    for (int i = 0; i < n; i++) out_byte(l, w[i]);
}

// a byte from SAPI through the window of three: SOH/STX n ~n starts a packet
static void wr_feed(serline_t *l, uint8_t b) {
    if (l->xm == XM_SEND && pkt_busy(&l->po) && !l->wr_n) {     // inside a packet: as it comes
        out_byte(l, b);
        return;
    }
    l->wr[l->wr_n++] = b;
    while (l->wr_n) {
        if (!header_start(l->wr[0])) {
            out_byte(l, l->wr[0]);
        } else if (l->wr_n < 3) {
            if (l->wr_n == 1) l->wr_ms = now_ms();
            return;                                     // the rest may come
        } else if (l->wr[2] == (uint8_t)~l->wr[1]) {
            xm_start(l, XM_SEND);
            l->xm_confirmed = true;
            pkt_begin(&l->po, l->wr[0]);
            for (int i = 0; i < 3; i++) out_pc(l, l->wr[i]);
            l->wr_n = 0;
            return;
        } else {
            out_byte(l, l->wr[0]);                      // not a header
        }
        memmove(l->wr, l->wr + 1, --l->wr_n);
        if (l->wr_n && header_start(l->wr[0])) l->wr_ms = now_ms();
    }
}

// a byte from the PC, as SAPI takes it: a packet header, EOT, the ACK of EOT, the receiver's NAK or C
static void xm_from_pc(serline_t *l, uint8_t b) {
    if (!l->xm_auto) return;
    if (pkt_busy(&l->pi)) {             // the data of a packet
        pkt_byte(&l->pi, b, l->sapi_crc);
        l->xm_ms = now_ms();
        return;
    }
    l->ph[0] = l->ph[1];
    l->ph[1] = l->ph[2];
    l->ph[2] = b;
    if (l->ph_n < 3) l->ph_n++;
    if (l->ph_n == 3 && header_start(l->ph[0]) && l->ph[2] == (uint8_t)~l->ph[1]) {
        xm_start(l, XM_RECV);
        l->xm_confirmed = true;
        pkt_begin(&l->pi, l->ph[0]);
        l->ph_n = 0;
        return;
    }
    if (l->xm) l->xm_ms = now_ms();
    if (b == NAK || b == 'C') l->pc_crc = b == 'C';    // a receiver on the PC: checksum or CRC
    if (b == EOT && l->xm == XM_RECV) l->eot = true;
    if (b == CAN && l->xm) xm_end(l);   // cancelled on the PC
    if (b == ACK && l->xm == XM_SEND && l->eot) xm_end(l);
}

const char *serline_set_charset(serline_t *l, bool utf8) {
    if (utf8 && !serline_can_convert(l)) return "UTF-8 only on a telnet side";
    wr_flush(l);
    l->utf8 = utf8;
    l->in_n = 0;
    return NULL;
}

void serline_set_xmodem(serline_t *l, bool on) {
    wr_flush(l);
    l->xm_auto = on;
    if (!on) xm_end(l);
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
    if (l->xm_auto) wr_feed(l, b);
    else out_pc(l, b);
}

// the next byte from the terminal: the window first
static int read_raw(serline_t *l) {
    int b;
    if (!l->rd_n) {
        b = tcpser_read(l->tcp);
    } else {
        b = l->rd[0];
        memmove(l->rd, l->rd + 1, --l->rd_n);
        if (l->rd_n && header_start(l->rd[0])) l->rd_ms = now_ms();
    }
    if (b >= 0) xm_from_pc(l, (uint8_t)b);
    return b;
}

// from the terminal: UTF-8 characters collected and given to SAPI as KOI-8cs2; an XMODEM packet header is seen
// before its bytes would be decoded
static int read_converted(serline_t *l) {
    if (l->out_i < l->out_n) return l->out[l->out_i++];
    for (;;) {
        if (converts(l) && l->xm_auto && !l->xm) {
            while (l->rd_n < 3) {
                int c = tcpser_read(l->tcp);
                if (c < 0) break;
                l->rd[l->rd_n++] = (uint8_t)c;
                if (l->rd_n == 1) l->rd_ms = now_ms();
            }
            if (l->rd_n && header_start(l->rd[0])) {
                if (l->rd_n == 3 && l->rd[2] == (uint8_t)~l->rd[1]) xm_start(l, XM_RECV);
                else if (l->rd_n < 3 && now_ms() - l->rd_ms < hold_ms(l)) return -1;  // the rest may come
            }
        }
        int b = read_raw(l);
        if (b < 0) return -1;
        if (!converts(l) || l->xm) return b;            // switched off meanwhile, or a transfer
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
    if (l->tcp) b = read_converted(l);
    if (b < 0 && l->usb) {
        b = usb_serial_read();
        if (b >= 0) xm_from_pc(l, (uint8_t)b);
    }
    return b;
}

void serline_poll(serline_t *l) {
    if (l->tcp) tcpser_poll(l->tcp);
    uint32_t now = now_ms();
    if (l->wr_n && now - l->wr_ms >= hold_ms(l)) wr_flush(l);                  // not a header
    if (l->xm && now - l->xm_ms > SERLINE_XM_QUIET_MS) xm_end(l);              // quiet: the transfer is over
    if (l->xm == XM_RECV && !l->xm_confirmed && now - l->xm_since > SERLINE_XM_CONFIRM_MS) xm_end(l);   // no packet
}

void serline_side(serline_t *l, char *b, size_t n) {
    size_t o = 0;
    b[0] = 0;
    const char *xm = !l->xm_auto ? "" : l->xm ? ", XMODEM now" : ", XMODEM auto";
    if (l->tcp) {
        const char *peer = tcpser_peer(l->tcp);
        o += (size_t)snprintf(b + o, n - o, "%s %u%s%s (%s%s)", l->telnet ? "telnet" : "raw TCP", l->tcp_port,
                              converts(l) ? " UTF-8" : l->telnet ? " binary" : "", xm, peer[0] ? "connected " : "nobody",
                              peer);
    } else if (l->tcp_port) {
        o += (size_t)snprintf(b + o, n - o, "TCP %u (off)", l->tcp_port);
    }
    if (l->usb && o < n) {
        o += (size_t)snprintf(b + o, n - o, "%sUSB COM port (%s)%s", o ? ", " : "",
                              usb_serial_connected() ? "open" : usb_pc() ? "closed" : "no PC", l->tcp ? "" : xm);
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
