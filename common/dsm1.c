// DSM-1 / DSM-1V, see dsm1.h. The UART follows SAPIemu src/chips/mhb1012.cpp: a character written to the data
// port goes to the shift register (TBRE again) when the previous one is out and leaves after one character time;
// a received character is on the line for one character time before DR is set, and the next one is taken only
// after the Z80 read the previous one (no overrun from a fast PC).
//
// Up to CARD_MAX cards (2026-10-19: two DSM-1 were common), each from the RAM pool (pool.h). The channels sit on
// 10h, 14h, 18h, 1Ch: core 1 finds one by bits 3-2 of the port. The cassette belongs to the first DSM-1.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "config.h"
#include "repo_fs.h"
#include "cards.h"
#include "pool.h"
#include "usb.h"
#include "serline.h"
#include "tape.h"
#include "dsm1.h"
#include "shell.h"

typedef struct dsm dsm_t;

typedef struct {
    bool on;
    uint8_t base;
    uint32_t baud;
    dsm_t *card;
    int ab;                             // 0 line A, 1 line B (DSM-1V)
    serline_t line;                     // the PC side
    char backend[48];                   // its DPI.INI value
    // registers (lock): the Z80 side on core 1, the line on core 0
    uint8_t modem_ctrl;
    bool dr, tbre, pe, fe, oe;
    uint8_t rx_data, thr;
    bool no_parity, two_stop, even;
    int word_bits;
    // the line (core 0)
    bool tx_busy, rx_busy;
    uint8_t tsr, rx_shift;
    uint32_t tx_done, rx_done, rx_ready;
    uint32_t last_us;                   // the cassette: tape time goes on by the time between runs
    uint32_t sent, received;
    volatile bool dcd;                  // copied by core 0 (the backend state is not for core 1)
} chan_t;

struct dsm {
    bool dsm1v;
    char name[12], tag[24];
    char section[24];                   // its DPI.INI section, for the settings changed at once
    chan_t ch[2];
};

static dsm_t *card[CARD_MAX];
static int n_card;
static chan_t *chan[4];                 // by the base: 10h, 14h, 18h, 1Ch
static dsm_t *tape_card;                // the DSM-1 with the cassette (the first one)
static dpi_lock_t lock;

static __force_inline chan_t *find(uint8_t port) {
    return chan[(port >> 2) & 3];
}

static bool connected(chan_t *c) {
    return serline_connected(&c->line);
}

static void pc_write(chan_t *c, uint8_t b) {
    serline_write(&c->line, b);
}

static int pc_read(chan_t *c) {
    return serline_read(&c->line);
}

static uint8_t __not_in_flash_func(dsm_read)(uint8_t port) {
    chan_t *c = find(port);
    uint8_t v = 0xFF;
    dpi_lock(&lock);
    switch (port & 3) {
    case 0:
        v = 0x10;                       // CTS, DSR active (0); RXD idle (1)
        if (!c->dcd) v |= 0x20;         // no terminal: DCD inactive
        if (c->pe) v |= 0x08;
        if (c->fe) v |= 0x04;
        if (c->oe) v |= 0x02;
        if ((c->dr && (c->modem_ctrl & 0x80)) || (c->tbre && (c->modem_ctrl & 0x40))) v |= 0x01;   // INTR
        break;
    case 1:
        v = (uint8_t)(0x3F | (c->dr ? 0x80 : 0) | (c->tbre ? 0x40 : 0));
        break;
    case 2:
        c->dr = false;
        v = c->rx_data;
        break;
    }
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(uart_reset)(chan_t *c) {
    c->dr = false;
    c->tbre = true;
    c->pe = c->fe = c->oe = false;
}

static void __not_in_flash_func(dsm_write)(uint8_t port, uint8_t data) {
    chan_t *c = find(port);
    dpi_lock(&lock);
    switch (port & 3) {
    case 0:
        c->modem_ctrl = data;
        break;
    case 1:                             // b0 PI, b1 SBS, b3-2 word length (b3 = NB1, b2 = NB2), b4 EPS
        c->no_parity = (data & 0x01) != 0;
        c->two_stop = (data & 0x02) != 0;
        c->word_bits = 5 + (((data >> 3) & 1) | (((data >> 2) & 1) << 1));
        c->even = (data & 0x10) != 0;
        break;
    case 2:
        c->thr = data;
        c->tbre = false;
        break;
    case 3:
        uart_reset(c);
        break;
    }
    dpi_unlock(&lock);
}

static int frame_bits(const chan_t *c) {
    return 1 + c->word_bits + (c->no_parity ? 0 : 1) + (c->two_stop ? 2 : 1);
}

// DSM-1 with KAZ: the UART clock comes from the recorder interface, 2400 Bd
static bool on_tape(const chan_t *c) {
    return c->card == tape_card && c->ab == 0 && (c->modem_ctrl & 0x10);
}

static uint32_t char_us(const chan_t *c) {
    uint32_t baud = on_tape(c) ? TAPE_BAUD : c->baud;
    return (uint32_t)(((uint64_t)frame_bits(c) * 1000000u + baud - 1) / baud);
}

// a byte from the tape: on the receive line now; the tape does not wait for the Z80 (overrun if it is late)
static void tape_deliver(uint8_t b) {
    chan_t *c = &tape_card->ch[0];
    dpi_lock(&lock);
    c->oe = c->dr;
    c->rx_data = b & (uint8_t)((1u << c->word_bits) - 1);
    c->dr = true;
    c->fe = c->pe = false;
    dpi_unlock(&lock);
    c->received++;
}

// ---- the line (core 0) ----

static void run(chan_t *c) {
    uint32_t now = time_us_32();
    uint32_t elapsed = now - c->last_us;
    c->last_us = now;
    bool kaz = on_tape(c);              // DSM-1 on the cassette: the terminal is off
    bool motor = kaz && (c->modem_ctrl & 0x20), rd = (c->modem_ctrl & 0x08) != 0;
    if (c->card == tape_card && c->ab == 0) {
        if (motor && rd) tape_play(elapsed, tape_deliver);
        else if (motor) tape_record_advance(elapsed);
        else tape_stop();
    }
    c->dcd = !kaz && connected(c);
    uint8_t mask = (uint8_t)((1u << c->word_bits) - 1);

    // transmitter
    if (c->tx_busy && (int32_t)(now - c->tx_done) >= 0) {
        c->tx_busy = false;
        if (!kaz) pc_write(c, c->tsr & mask);
        c->sent++;
    }
    dpi_lock(&lock);
    if (!c->tx_busy && !c->tbre) {
        c->tsr = c->thr;
        c->tbre = true;                 // the holding register is free again
        c->tx_busy = true;
        c->tx_done = now + char_us(c);
        if (motor && !rd) {
            dpi_unlock(&lock);
            tape_record_char(c->tsr & mask, (uint8_t)frame_bits(c));   // to the recorder
            dpi_lock(&lock);
        }
    }
    dpi_unlock(&lock);

    // receiver
    if (c->rx_busy && (int32_t)(now - c->rx_done) >= 0) {
        c->rx_busy = false;
        dpi_lock(&lock);
        c->oe = c->dr;
        c->rx_data = c->rx_shift & mask;
        c->dr = true;
        c->fe = c->pe = false;
        dpi_unlock(&lock);
        c->received++;
    }
    if (!c->rx_busy && !c->dr && !kaz) {   // pacing: one character at a time
        int b = pc_read(c);
        if (b >= 0) {
            c->rx_shift = (uint8_t)b;
            c->rx_busy = true;
            // the next character starts when the last one has been received, at most one character time from
            // now: a line idle for 35.8 min made the old rx_ready look like the future (signed difference), and a
            // character from the PC then waited until time_us_32 wrapped, up to 36 min (2026-10-17)
            uint32_t ch_us = char_us(c);
            int32_t ahead = (int32_t)(c->rx_ready - now);
            uint32_t start = ahead > 0 && (uint32_t)ahead <= ch_us ? c->rx_ready : now;
            c->rx_done = start + ch_us;
            c->rx_ready = c->rx_done;
        }
    }
}

void dsm1_poll(void) {
    for (int k = 0; k < n_card; k++) {
        for (int i = 0; i < 2; i++) {
            chan_t *c = &card[k]->ch[i];
            if (!c->on) continue;
            run(c);
            serline_poll(&c->line);
        }
    }
}

void dsm1_reset(void) {
    dpi_lock(&lock);
    for (int k = 0; k < n_card; k++) {
        for (int i = 0; i < 2; i++) {
            card[k]->ch[i].modem_ctrl = 0;  // /RES: terminal mode, motor off
            uart_reset(&card[k]->ch[i]);
        }
    }
    dpi_unlock(&lock);
}

// over a restart of the DPI (warm.h): the frame and the modem control the BIOS set; a pair of functions per card
typedef struct {
    uint8_t modem_ctrl, word_bits;
    bool no_parity, two_stop, even;
} kept_t;

static void keep_save_d(dsm_t *d, void *buf) {
    kept_t *k = buf;
    dpi_lock(&lock);
    for (int i = 0; i < 2; i++) {
        k[i].modem_ctrl = d->ch[i].modem_ctrl;
        k[i].word_bits = (uint8_t)d->ch[i].word_bits;
        k[i].no_parity = d->ch[i].no_parity;
        k[i].two_stop = d->ch[i].two_stop;
        k[i].even = d->ch[i].even;
    }
    dpi_unlock(&lock);
}

static void keep_restore_d(dsm_t *d, const void *buf) {
    const kept_t *k = buf;
    for (int i = 0; i < 2; i++) {
        chan_t *c = &d->ch[i];
        if (!c->on || k[i].word_bits < 5 || k[i].word_bits > 8) continue;
        c->modem_ctrl = k[i].modem_ctrl;
        c->word_bits = k[i].word_bits;
        c->no_parity = k[i].no_parity;
        c->two_stop = k[i].two_stop;
        c->even = k[i].even;
    }
}

static void keep_save_0(void *buf) { keep_save_d(card[0], buf); }
static void keep_save_1(void *buf) { keep_save_d(card[1], buf); }
static void keep_restore_0(const void *buf) { keep_restore_d(card[0], buf); }
static void keep_restore_1(const void *buf) { keep_restore_d(card[1], buf); }

// ---- configuration ----

// 2026-10-28: DPI.INI up to 921600 by hand, 'lines set' and the web up to 460800 as a real card (Libor's has 230400
// and 460800). The line loses nothing (the next character only after the Z80 read the last one); CP/M takes about
// 1.8 KB/s through BDOS at any of these speeds (docs/mereni.md).
#define DSM_BAUD_MAX 921600
#define DSM_BAUD_SET_MAX 460800

static bool config_channel(const char *section, chan_t *c, const char *base_key, const char *baud_key,
                           const char *backend_key, uint32_t default_baud) {
    static char v[40];
    uint32_t n;
    if (!config_get(section, base_key, v, sizeof(v)) || !v[0]) return false;
    if (!config_num(v, 0x1C, &n) || (n != 0x10 && n != 0x14 && n != 0x18 && n != 0x1C)) {
        config_problem("DPI.INI [%s] %s=%s: 10h, 14h, 18h or 1Ch", section, base_key, v);
        return false;
    }
    if (chan[(n >> 2) & 3]) {
        config_problem("DPI.INI [%s] %s=%s: another DSM line is there", section, base_key, v);
        return false;
    }
    c->base = (uint8_t)n;
    c->baud = default_baud;
    if (config_get(section, baud_key, v, sizeof(v))) {
        if (config_num(v, DSM_BAUD_MAX, &n) && n >= 50) c->baud = n;
        else config_problem("DPI.INI [%s] %s=%s: 50-921600, %lu kept", section, baud_key, v, (unsigned long)c->baud);
    }
    if (!config_get(section, backend_key, c->backend, sizeof(c->backend))) c->backend[0] = 0;
    c->word_bits = 8;
    c->no_parity = true;
    c->tbre = true;
    c->on = true;
    chan[(c->base >> 2) & 3] = c;
    return true;
}

bool dsm1_init(const char *section, int n) {
    static char v[40];
    if (!config_get(section, "type", v, sizeof(v)) || n_card >= CARD_MAX) return false;
    bool dsm1v = !strcasecmp(v, "DSM-1V");
    if (!dsm1v && strcasecmp(v, "DSM-1")) {
        config_problem("DPI.INI [%s] type=%s: DSM-1 or DSM-1V, card off", section, v);
        return false;
    }
    dsm_t *d = pool_take("DSM-1", sizeof(dsm_t));
    if (!d) {
        config_problem("DSM-1: no RAM in the pool ('mem'), card off");
        return false;
    }
    d->dsm1v = dsm1v;
    snprintf(d->section, sizeof(d->section), "%s", section);
    if (n) snprintf(d->name, sizeof(d->name), "%s #%d", dsm1v ? "DSM-1V" : "DSM-1", n + 1);
    else snprintf(d->name, sizeof(d->name), "%s", dsm1v ? "DSM-1V" : "DSM-1");
    for (int i = 0; i < 2; i++) {
        d->ch[i].card = d;
        d->ch[i].ab = i;
    }
    uint32_t def = dsm1v ? 115200 : 600;
    if (!config_channel(section, &d->ch[0], "base", "baud", "backend", def)) {
        config_problem("DPI.INI [%s]: no free channel base, card off", section);
        return false;
    }
    if (dsm1v) config_channel(section, &d->ch[1], "base_b", "baud_b", "backend_b", def);
    if (!dsm1v) {
        if (!tape_card) {
            tape_card = d;
            if (config_get(section, "tape", v, sizeof(v)) && v[0]) {
                static char w[8];
                bool wp = config_get(section, "tape_wp", w, sizeof(w)) && w[0] == '1';
                tape_load(v, wp);
            }
        } else {
            config_log("%s: the cassette stays with the first DSM-1", d->name);
        }
    }
    snprintf(d->tag, sizeof(d->tag), "%s %02Xh %02Xh", dsm1v ? "DSM-1V" : "DSM-1", d->ch[0].base,
             d->ch[1].on ? d->ch[1].base : 0);
    warm_keep(d->tag, 2 * sizeof(kept_t), n_card ? keep_save_1 : keep_save_0, n_card ? keep_restore_1 : keep_restore_0);
    card[n_card++] = d;
    for (int i = 0; i < 2; i++) {
        chan_t *c = &d->ch[i];
        if (!c->on) continue;
        static char label[24], s[80];
        snprintf(label, sizeof(label), "%s line %c, %02Xh", dsm1v ? "DSM-1V" : "DSM-1", 'A' + i, c->base);
        serline_open(&c->line, section, i ? "backend_b" : "backend", c->backend, label);
        static char cs[16];
        if (!config_get(section, i ? "charset_b" : "charset", cs, sizeof(cs))) cs[0] = 0;
        serline_charset(&c->line, section, i ? "charset_b" : "charset", cs);
        if (!config_get(section, i ? "xmodem_b" : "xmodem", cs, sizeof(cs))) cs[0] = 0;
        serline_xmodem(&c->line, section, i ? "xmodem_b" : "xmodem", cs);
        serline_set_hold_ms(&c->line, 3 * char_us(c) / 1000u + 10u);
        devio_map(c->base, (uint8_t)(c->base + 3), dsm_read, dsm_write, DEVIO_WRITE_WAIT);
        serline_side(&c->line, s, sizeof(s));
        config_log("%s channel %c on %02Xh-%02Xh, %lu Bd, PC side: %s", d->name, 'A' + i, c->base, c->base + 3,
                   (unsigned long)c->baud, s);
    }
    return true;
}

bool dsm1_has_tape(void) {
    return tape_card != NULL;
}

uint8_t dsm1_tape_port(void) {
    return tape_card ? tape_card->ch[0].base : 0;
}

void dsm1_print(void) {
    for (int k = 0; k < n_card; k++) {
        dsm_t *d = card[k];
        if (d->ch[1].on) {
            sh_head(d->name, "%02Xh-%02Xh, %02Xh-%02Xh", d->ch[0].base, d->ch[0].base + 3, d->ch[1].base,
                    d->ch[1].base + 3);
        } else {
            sh_head(d->name, "%02Xh-%02Xh", d->ch[0].base, d->ch[0].base + 3);
        }
        for (int i = 0; i < 2; i++) {
            chan_t *c = &d->ch[i];
            if (!c->on) continue;
            char label[12];
            static char s[96];
            snprintf(label, sizeof(label), "line %c", 'A' + i);
            serline_side(&c->line, s, sizeof(s));
            sh_line(label, "%lu Bd %d%c%d to %s, %lu B sent, %lu B received", (unsigned long)c->baud, c->word_bits,
                    c->no_parity ? 'N' : (c->even ? 'E' : 'O'), c->two_stop ? 2 : 1, s, (unsigned long)c->sent,
                    (unsigned long)c->received);
            if (sh_detail()) {
                snprintf(label, sizeof(label), "8250 %c", 'A' + i);
                sh_line(label, "modem %02X, DR %d TBRE %d, DCD %s", c->modem_ctrl, c->dr, c->tbre,
                        c->dcd ? "active" : "inactive");
            }
        }
    }
}

// console: tape [load <file> [wp] | new <file> | eject | rewind | wp on|off]
void dsm1_tape_command(char *args) {
    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (!tape_card) {
        printf("no DSM-1 with a cassette ([card.dsm] type=DSM-1)\n");
        return;
    }
    if (!cmd) {
        sh_head(tape_card->name, "%02Xh-%02Xh, cassette", tape_card->ch[0].base, tape_card->ch[0].base + 3);
    } else if (!strcmp(cmd, "load") && rest && *rest) {
        bool wp = false;
        size_t n = strlen(rest);
        if (n > 3 && !strcmp(rest + n - 3, " wp")) {
            wp = true;
            rest[n - 3] = 0;
        }
        tape_load(rest, wp);
    } else if (!strcmp(cmd, "new") && rest && *rest) {
        tape_new(rest);
    } else if (!strcmp(cmd, "eject")) {
        tape_eject();
    } else if (!strcmp(cmd, "rewind")) {
        tape_rewind();
    } else if (!strcmp(cmd, "wp") && rest) {
        tape_set_wp(!strcmp(rest, "on"));
    } else {
        printf("usage: tape [load <file> [wp] | new <file> | eject | rewind | wp on|off]\n");
        return;
    }
    tape_print();
}

// the devio name of a card is that of the section ("DSM-1"); the web draws the panel of the type (2026-10-21: an
// emulated DSM-1V had the two FRB connectors of a DSM-1 in the rack)
const char *dsm1_card_name(int k) {
    return k >= 0 && k < n_card ? card[k]->name : NULL;
}

static chan_t *chan_at(uint8_t port) {
    chan_t *c = chan[(port >> 2) & 3];
    return c && c->on && c->base == port ? c : NULL;
}

// 'lines set <port> baud|charset|xmodem <value>' and the web (2026-10-28): at once, and into DPI.INI
const char *dsm1_line_set(uint8_t port, const char *what, const char *value) {
    static char why[64];
    chan_t *c = chan_at(port);
    if (!c) return "no emulated DSM-1 line there";
    const char *section = c->card->section;
    bool b = c->ab != 0;
    char v[16];
    const char *key;
    uint32_t n;
    if (!strcasecmp(what, "baud")) {
        if (!config_num(value, DSM_BAUD_SET_MAX, &n) || n < 50) return "a speed of 50-460800 Bd (up to 921600 in DPI.INI by hand)";
        c->baud = n;                    // the next character on its new time (core 0, as the line)
        serline_set_hold_ms(&c->line, 3 * char_us(c) / 1000u + 10u);
        key = b ? "baud_b" : "baud";
        snprintf(v, sizeof(v), "%lu", (unsigned long)n);
    } else if (!strcasecmp(what, "charset")) {
        bool utf8 = !strcasecmp(value, "utf-8") || !strcasecmp(value, "utf8");
        if (!utf8 && strcasecmp(value, "none") && strcasecmp(value, "binary") && strcasecmp(value, "bin")) {
            return "charset utf-8 or binary";
        }
        const char *e = serline_set_charset(&c->line, utf8);
        if (e) return e;
        key = b ? "charset_b" : "charset";
        snprintf(v, sizeof(v), "%s", utf8 ? "utf-8" : "none");
    } else if (!strcasecmp(what, "xmodem")) {
        bool on = !strcmp(value, "1") || !strcasecmp(value, "on");
        if (!on && strcmp(value, "0") && strcasecmp(value, "off")) return "xmodem on or off";
        serline_set_xmodem(&c->line, on);
        key = b ? "xmodem_b" : "xmodem";
        snprintf(v, sizeof(v), "%s", on ? "1" : "0");
    } else {
        return "baud, charset or xmodem";
    }
    if (config_set_now(section, key, v) != 0) {
        snprintf(why, sizeof(why), "set now, but DPI.INI [%s] %s=%s not saved", section, key, v);
        return why;
    }
    return NULL;
}

void dsm1_line_state(uint8_t port, int *charset, bool *xmodem, bool *binary) {
    chan_t *c = chan_at(port);
    *charset = !c || !serline_can_convert(&c->line) ? 0 : serline_utf8(&c->line) ? 2 : 1;
    *xmodem = c && c->line.xm_auto;
    *binary = c && serline_binary(&c->line);
}

int dsm1_lines(uint8_t port[4], uint32_t baud[4], uint8_t which[4]) {
    int n = 0;
    for (int k = 0; k < n_card; k++) {
        for (int i = 0; i < 2; i++) {
            if (!card[k]->ch[i].on || n >= 4) continue;
            port[n] = card[k]->ch[i].base;
            baud[n] = card[k]->ch[i].baud;
            which[n++] = (uint8_t)k;
        }
    }
    return n;
}
