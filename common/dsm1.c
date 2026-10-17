// DSM-1 / DSM-1V, see dsm1.h. The UART follows SAPIemu src/chips/mhb1012.cpp: a character written to the data
// port goes to the shift register (TBRE again) when the previous one is out and leaves after one character time;
// a received character is on the line for one character time before DR is set, and the next one is taken only
// after the Z80 read the previous one (no overrun from a fast PC).

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "warm.h"
#include "config.h"
#include "usb.h"
#include "serline.h"
#include "tape.h"
#include "dsm1.h"
#include "shell.h"

#define SECTION "card.dsm"

typedef struct {
    bool on;
    uint8_t base;
    uint32_t baud;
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
} chan_t;

static chan_t ch[2];
static dpi_lock_t lock;
static bool cassette_card;              // DSM-1 (has KAZ), not DSM-1V
static bool on;

static chan_t *__not_in_flash_func(find)(uint8_t port) {
    uint8_t b = port & 0xFC;
    return ch[0].on && ch[0].base == b ? &ch[0] : &ch[1];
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

static volatile bool dcd[2];            // copied by core 0 (the backend state is not for core 1)

static uint8_t __not_in_flash_func(dsm_read)(uint8_t port) {
    chan_t *c = find(port);
    uint8_t v = 0xFF;
    dpi_lock(&lock);
    switch (port & 3) {
    case 0:
        v = 0x10;                       // CTS, DSR active (0); RXD idle (1)
        if (!dcd[c - ch]) v |= 0x20;    // no terminal: DCD inactive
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
    return cassette_card && c == &ch[0] && (c->modem_ctrl & 0x10);
}

static uint32_t char_us(const chan_t *c) {
    uint32_t baud = on_tape(c) ? TAPE_BAUD : c->baud;
    return (uint32_t)(((uint64_t)frame_bits(c) * 1000000u + baud - 1) / baud);
}

// a byte from the tape: on the receive line now; the tape does not wait for the Z80 (overrun if it is late)
static void tape_deliver(uint8_t b) {
    chan_t *c = &ch[0];
    dpi_lock(&lock);
    c->oe = c->dr;
    c->rx_data = b & (uint8_t)((1u << c->word_bits) - 1);
    c->dr = true;
    c->fe = c->pe = false;
    dpi_unlock(&lock);
    c->received++;
}

// ---- the line (core 0) ----

static void run(chan_t *c, int i) {
    uint32_t now = time_us_32();
    uint32_t elapsed = now - c->last_us;
    c->last_us = now;
    bool kaz = on_tape(c);              // DSM-1 on the cassette: the terminal is off
    bool motor = kaz && (c->modem_ctrl & 0x20), rd = (c->modem_ctrl & 0x08) != 0;
    if (cassette_card && i == 0) {
        if (motor && rd) tape_play(elapsed, tape_deliver);
        else if (motor) tape_record_advance(elapsed);
        else tape_stop();
    }
    dcd[i] = !kaz && connected(c);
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
    if (!on) return;
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on) continue;
        run(&ch[i], i);
        serline_poll(&ch[i].line);
    }
}

void dsm1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    for (int i = 0; i < 2; i++) {
        ch[i].modem_ctrl = 0;           // /RES: terminal mode, motor off
        uart_reset(&ch[i]);
    }
    dpi_unlock(&lock);
}

// over a restart of the DPI (warm.h): the frame and the modem control the BIOS set
typedef struct {
    uint8_t modem_ctrl, word_bits;
    bool no_parity, two_stop, even;
} kept_t;

static void keep_save(void *buf) {
    kept_t *k = buf;
    dpi_lock(&lock);
    for (int i = 0; i < 2; i++) {
        k[i].modem_ctrl = ch[i].modem_ctrl;
        k[i].word_bits = (uint8_t)ch[i].word_bits;
        k[i].no_parity = ch[i].no_parity;
        k[i].two_stop = ch[i].two_stop;
        k[i].even = ch[i].even;
    }
    dpi_unlock(&lock);
}

static void keep_restore(const void *buf) {
    const kept_t *k = buf;
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on || k[i].word_bits < 5 || k[i].word_bits > 8) continue;
        ch[i].modem_ctrl = k[i].modem_ctrl;
        ch[i].word_bits = k[i].word_bits;
        ch[i].no_parity = k[i].no_parity;
        ch[i].two_stop = k[i].two_stop;
        ch[i].even = k[i].even;
    }
}

// ---- configuration ----

static bool config_channel(chan_t *c, const char *base_key, const char *baud_key, const char *backend_key,
                           uint32_t default_baud) {
    static char v[40];
    uint32_t n;
    if (!config_get(SECTION, base_key, v, sizeof(v)) || !v[0]) return false;
    if (!config_num(v, 0x1C, &n) || (n != 0x10 && n != 0x14 && n != 0x18 && n != 0x1C)) {
        config_problem("DPI.INI [" SECTION "] %s=%s: 10h, 14h, 18h or 1Ch", base_key, v);
        return false;
    }
    c->base = (uint8_t)n;
    c->baud = default_baud;
    if (config_get(SECTION, baud_key, v, sizeof(v))) {
        if (config_num(v, 230400, &n) && n >= 50) c->baud = n;
        else config_problem("DPI.INI [" SECTION "] %s=%s: 50-230400, %lu kept", baud_key, v, (unsigned long)c->baud);
    }
    if (!config_get(SECTION, backend_key, c->backend, sizeof(c->backend))) c->backend[0] = 0;
    c->word_bits = 8;
    c->no_parity = true;
    c->tbre = true;
    c->on = true;
    return true;
}

bool dsm1_init(void) {
    static char v[40];
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    bool dsm1v = !strcasecmp(v, "DSM-1V");
    if (!dsm1v && strcasecmp(v, "DSM-1")) {
        config_problem("DPI.INI [" SECTION "] type=%s: DSM-1 or DSM-1V, card off", v);
        return false;
    }
    cassette_card = !dsm1v;
    if (cassette_card && config_get(SECTION, "tape", v, sizeof(v)) && v[0]) {
        static char w[8];
        bool wp = config_get(SECTION, "tape_wp", w, sizeof(w)) && w[0] == '1';
        tape_load(v, wp);
    }
    uint32_t def = dsm1v ? 115200 : 600;
    if (!config_channel(&ch[0], "base", "baud", "backend", def)) {
        config_problem("DPI.INI [" SECTION "]: no channel base, card off");
        return false;
    }
    if (dsm1v && config_channel(&ch[1], "base_b", "baud_b", "backend_b", def) && ch[1].base == ch[0].base) {
        config_problem("DPI.INI [" SECTION "]: channels A and B on the same base, B off");
        ch[1].on = false;
    }
    on = true;
    static char tag[24];
    snprintf(tag, sizeof(tag), "%s %02Xh %02Xh", dsm1v ? "DSM-1V" : "DSM-1", ch[0].base, ch[1].on ? ch[1].base : 0);
    warm_keep(tag, 2 * sizeof(kept_t), keep_save, keep_restore);
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on) continue;
        static char label[24], s[80];
        snprintf(label, sizeof(label), "%s line %c, %02Xh", dsm1v ? "DSM-1V" : "DSM-1", 'A' + i, ch[i].base);
        serline_open(&ch[i].line, SECTION, i ? "backend_b" : "backend", ch[i].backend, label);
        static char cs[16];
        if (!config_get(SECTION, i ? "charset_b" : "charset", cs, sizeof(cs))) cs[0] = 0;
        serline_charset(&ch[i].line, SECTION, i ? "charset_b" : "charset", cs);
        devio_map(ch[i].base, (uint8_t)(ch[i].base + 3), dsm_read, dsm_write, DEVIO_WRITE_WAIT);
        serline_side(&ch[i].line, s, sizeof(s));
        config_log("%s channel %c on %02Xh-%02Xh, %lu Bd, PC side: %s", dsm1v ? "DSM-1V" : "DSM-1", 'A' + i,
                   ch[i].base, ch[i].base + 3, (unsigned long)ch[i].baud, s);
    }
    return true;
}

bool dsm1_has_tape(void) {
    return on && cassette_card;
}

void dsm1_print(void) {
    if (!on) return;
    const char *name = cassette_card ? "DSM-1" : "DSM-1V";
    if (ch[1].on) sh_head(name, "%02Xh-%02Xh, %02Xh-%02Xh", ch[0].base, ch[0].base + 3, ch[1].base, ch[1].base + 3);
    else sh_head(name, "%02Xh-%02Xh", ch[0].base, ch[0].base + 3);
    for (int i = 0; i < 2; i++) {
        chan_t *c = &ch[i];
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
                    dcd[i] ? "active" : "inactive");
        }
    }
}

// console: tape [load <file> [wp] | new <file> | eject | rewind | wp on|off]
void dsm1_tape_command(char *args) {
    char *rest = NULL;
    char *cmd = args ? strtok_r(args, " ", &rest) : NULL;
    if (!on || !cassette_card) {
        printf("no DSM-1 with a cassette ([card.dsm] type=DSM-1)\n");
        return;
    }
    if (!cmd) {
        sh_head("DSM-1", "%02Xh-%02Xh, cassette", ch[0].base, ch[0].base + 3);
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

void dsm1_lines(uint8_t port[2], uint32_t baud[2]) {
    for (int i = 0; i < 2; i++) {
        port[i] = on && ch[i].on ? ch[i].base : 0;
        baud[i] = ch[i].baud;
    }
}
