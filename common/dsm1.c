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
#include "config.h"
#include "usb.h"
#include "tcpser.h"
#include "tape.h"
#include "dsm1.h"
#include "shell.h"

#define SECTION "card.dsm"

enum { BK_NONE, BK_USB, BK_TCP };

typedef struct {
    bool on;
    uint8_t base;
    uint32_t baud;
    int backend;
    tcpser_t *tcp;                      // BK_TCP
    uint16_t tcp_port;
    bool telnet;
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

static bool connected(const chan_t *c) {
    if (c->backend == BK_USB) return usb_serial_connected();
    if (c->backend == BK_TCP) return c->tcp && tcpser_connected(c->tcp);
    return false;
}

static void pc_write(chan_t *c, uint8_t b) {
    if (c->backend == BK_USB) usb_serial_write(b);
    else if (c->backend == BK_TCP && c->tcp) tcpser_write(c->tcp, b);
}

static int pc_read(chan_t *c) {
    if (c->backend == BK_USB) return usb_serial_read();
    if (c->backend == BK_TCP && c->tcp) return tcpser_read(c->tcp);
    return -1;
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
            uint32_t start = (int32_t)(now - c->rx_ready) > 0 ? now : c->rx_ready;
            c->rx_done = start + char_us(c);
            c->rx_ready = c->rx_done;
        }
    }
}

void dsm1_poll(void) {
    if (!on) return;
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on) continue;
        run(&ch[i], i);
        if (ch[i].tcp) tcpser_poll(ch[i].tcp);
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

// ---- configuration ----

static bool config_channel(chan_t *c, const char *base_key, const char *baud_key, const char *backend_key,
                           uint32_t default_baud, bool usb_taken) {
    static char v[40];
    uint32_t n;
    if (!config_get(SECTION, base_key, v, sizeof(v)) || !v[0]) return false;
    if (!config_num(v, 0x1C, &n) || (n != 0x10 && n != 0x14 && n != 0x18 && n != 0x1C)) {
        config_log("DPI.INI [" SECTION "] %s=%s: 10h, 14h, 18h or 1Ch", base_key, v);
        return false;
    }
    c->base = (uint8_t)n;
    c->baud = default_baud;
    if (config_get(SECTION, baud_key, v, sizeof(v))) {
        if (config_num(v, 230400, &n) && n >= 50) c->baud = n;
        else config_log("DPI.INI [" SECTION "] %s=%s: 50-230400, %lu kept", baud_key, v, (unsigned long)c->baud);
    }
    c->backend = BK_NONE;
    bool has = config_get(SECTION, backend_key, v, sizeof(v)) && v[0];
    if (has && !strcasecmp(v, "usb")) {
        if (usb_taken || !usb_serial_claim("DSM-1")) {
            config_log("DPI.INI [" SECTION "] %s=usb: the USB serial port is taken (%s)", backend_key,
                       usb_taken ? "channel A" : usb_serial_owner());
        } else {
            static char what[32];
            snprintf(what, sizeof(what), "%s line %c, %02Xh", cassette_card ? "DSM-1" : "DSM-1V",
                     c == &ch[0] ? 'A' : 'B', c->base);
            usb_serial_describe(what);
            c->backend = BK_USB;
        }
    } else if (has && (!strncasecmp(v, "telnet:", 7) || !strncasecmp(v, "raw:", 4))) {
        c->telnet = (v[0] | 0x20) == 't';
        if (config_num(strchr(v, ':') + 1, 65535, &n) && n) {
            c->tcp_port = (uint16_t)n;
            c->backend = BK_TCP;
        } else {
            config_log("DPI.INI [" SECTION "] %s=%s: telnet:port or raw:port", backend_key, v);
        }
    } else if (has && strcasecmp(v, "none")) {
        config_log("DPI.INI [" SECTION "] %s=%s: usb, telnet:port, raw:port or none", backend_key, v);
    }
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
        config_log("DPI.INI [" SECTION "] type=%s: DSM-1 or DSM-1V, card off", v);
        return false;
    }
    cassette_card = !dsm1v;
    if (cassette_card && config_get(SECTION, "tape", v, sizeof(v)) && v[0]) {
        static char w[8];
        bool wp = config_get(SECTION, "tape_wp", w, sizeof(w)) && w[0] == '1';
        tape_load(v, wp);
    }
    uint32_t def = dsm1v ? 115200 : 600;
    if (!config_channel(&ch[0], "base", "baud", "backend", def, false)) {
        config_log("DPI.INI [" SECTION "]: no channel base, card off");
        return false;
    }
    if (dsm1v && config_channel(&ch[1], "base_b", "baud_b", "backend_b", def, ch[0].backend == BK_USB) &&
        ch[1].base == ch[0].base) {
        config_log("DPI.INI [" SECTION "]: channels A and B on the same base, B off");
        ch[1].on = false;
    }
    on = true;
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on) continue;
        if (ch[i].backend == BK_USB) usb_serial_start();
        if (ch[i].backend == BK_TCP) {
            ch[i].tcp = tcpser_open(ch[i].tcp_port, ch[i].telnet);
            if (!ch[i].tcp) config_log("DSM-1 %c: TCP port %u cannot listen", 'A' + i, ch[i].tcp_port);
        }
        devio_map(ch[i].base, (uint8_t)(ch[i].base + 3), dsm_read, dsm_write, DEVIO_WRITE_WAIT);
        config_log("%s channel %c on %02Xh-%02Xh, %lu Bd, PC side: %s %u", dsm1v ? "DSM-1V" : "DSM-1", 'A' + i,
                   ch[i].base, ch[i].base + 3, (unsigned long)ch[i].baud, ch[i].backend == BK_USB ? "USB serial" :
                   ch[i].backend == BK_TCP ? (ch[i].telnet ? "telnet port" : "raw TCP port") : "none", ch[i].tcp_port);
    }
    return true;
}

// what is on the other end of the line
static void side(const chan_t *c, char *b, size_t n) {
    if (c->backend == BK_USB) snprintf(b, n, "to the second USB COM port%s", connected(c) ? " (open)" : "");
    else if (c->backend == BK_TCP) snprintf(b, n, "to %s port %u%s", c->telnet ? "telnet" : "TCP", c->tcp_port,
                                            connected(c) ? " (connected)" : "");
    else snprintf(b, n, "not connected");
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
        char label[12], s[64];
        snprintf(label, sizeof(label), "line %c", 'A' + i);
        side(c, s, sizeof(s));
        sh_line(label, "%lu Bd %d%c%d %s, %lu B sent, %lu B received", (unsigned long)c->baud, c->word_bits,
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
