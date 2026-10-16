// DSP-1, see dsp1.h. The 8251 registers are on core 1 (devio handlers, under the lock), the line (character
// times, the PC side) on core 0, as in dsm1.c.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "config.h"
#include "usb.h"
#include "tcpser.h"
#include "dsp1.h"
#include "shell.h"

#define SECTION "card.dsp"

enum { BK_NONE, BK_USB, BK_TCP };
enum { ST_TXRDY = 0x01, ST_RXRDY = 0x02, ST_TXE = 0x04, ST_PE = 0x08, ST_OE = 0x10, ST_FE = 0x20, ST_DSR = 0x80 };
enum { CMD_TXEN = 0x01, CMD_RXE = 0x04, CMD_ER = 0x10, CMD_IR = 0x40 };

typedef struct {
    bool on;
    uint8_t port;                       // data port (control = port + 1)
    const char *name;                   // X2 / X3
    int rate;                           // N of SA3 / SA4
    int backend;
    tcpser_t *tcp;
    uint16_t tcp_port;
    bool telnet;
    // 8251 (lock)
    uint8_t mode, cmd;
    int expect;                         // 0 = mode instruction next, 1 = command, 2/3 = sync characters
    uint8_t thr, rx_data;
    bool thr_empty, tsr_busy, rxrdy, oe;
    // the line (core 0)
    uint8_t tsr, rx_shift;
    bool rx_busy;
    uint32_t tx_done, rx_done, rx_ready;
    uint32_t sent, received;
} chan_t;

static chan_t ch[2];                    // [0] channel 2 (X2), [1] channel 1 (X3)
static dpi_lock_t lock;
static bool on, cts_follows;
static uint8_t high = 0x40, mask_port = 0x4C, mask;
static volatile bool cts[2];            // the cable: set by core 0

static chan_t *__not_in_flash_func(find)(uint8_t port) {
    return (port & 0xFE) == ch[0].port && ch[0].on ? &ch[0] : &ch[1];
}

static void __not_in_flash_func(uart_reset)(chan_t *c) {
    c->mode = 0x4E;
    c->cmd = 0;
    c->expect = 0;
    c->thr_empty = true;
    c->tsr_busy = false;
    c->rxrdy = c->oe = false;
}

static uint8_t __not_in_flash_func(dsp_read)(uint8_t port) {
    if (port == mask_port) return 0xFF;                 // the mask is write only (an undriven bus)
    chan_t *c = find(port);
    uint8_t v;
    dpi_lock(&lock);
    if (!(port & 1)) {
        c->rxrdy = false;
        v = c->rx_data;
    } else {
        v = 0;
        if (c->thr_empty) v |= ST_TXRDY;
        if (c->rxrdy) v |= ST_RXRDY;
        if (c->thr_empty && !c->tsr_busy) v |= ST_TXE;
        if (c->oe) v |= ST_OE;
        if (cts[c - ch]) v |= ST_DSR;                   // the terminal is ready (DSR with CTS in the cable)
    }
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(dsp_write)(uint8_t port, uint8_t v) {
    if (port == mask_port) {
        mask = v & 0x0F;                                // INT0 is not emulated
        return;
    }
    chan_t *c = find(port);
    dpi_lock(&lock);
    if (!(port & 1)) {
        c->thr = v;
        c->thr_empty = false;
    } else if (c->expect == 0) {                        // mode instruction
        c->mode = v;
        c->expect = (v & 3) ? 1 : ((v & 0x80) ? 3 : 2); // sync mode: one or two sync characters follow
    } else if (c->expect >= 2) {
        c->expect = c->expect == 2 ? 3 : 1;
    } else if (v & CMD_IR) {                            // internal reset: a mode instruction comes next
        c->expect = 0;
        c->cmd = 0;
    } else {
        if (v & CMD_ER) c->oe = false;
        c->cmd = v;
    }
    dpi_unlock(&lock);
}

// ---- the line (core 0) ----

static int frame_bits(const chan_t *c) {
    int data = 5 + ((c->mode >> 2) & 3), parity = (c->mode & 0x10) ? 1 : 0;
    return 1 + data + parity + ((c->mode >> 6) >= 2 ? 2 : 1);   // 1.5 stop bits rounded up
}

static uint32_t char_us(const chan_t *c) {
    static const uint32_t factor[4] = {1, 1, 16, 64};
    uint32_t txc = c->rate >= 6 ? 3200u : 153600u >> c->rate;
    return (uint32_t)(((uint64_t)frame_bits(c) * factor[c->mode & 3] * 1000000u + txc - 1) / txc);
}

static bool connected(const chan_t *c) {
    if (c->backend == BK_USB) return usb_serial_connected();
    if (c->backend == BK_TCP) return c->tcp && tcpser_connected(c->tcp);
    return false;
}

static void run(chan_t *c, int i) {
    uint32_t now = time_us_32();
    bool ready = cts_follows ? connected(c) : true;
    cts[i] = ready;
    dpi_lock(&lock);
    bool async = (c->mode & 3) != 0;
    uint8_t dmask = (uint8_t)((1u << (5 + ((c->mode >> 2) & 3))) - 1);
    dpi_unlock(&lock);
    if (!async) return;                                 // synchronous mode: nothing moves
    // transmitter: a character leaves the shift register one frame after it went in
    dpi_lock(&lock);
    bool done = c->tsr_busy && (int32_t)(now - c->tx_done) >= 0;
    if (done) c->tsr_busy = false;
    uint8_t out = c->tsr & dmask;
    if (!c->tsr_busy && !c->thr_empty && (c->cmd & CMD_TXEN) && ready) {
        c->tsr = c->thr;
        c->thr_empty = true;
        c->tsr_busy = true;
        c->tx_done = now + char_us(c);
    }
    dpi_unlock(&lock);
    if (done) {
        if (c->backend == BK_USB) usb_serial_write(out);
        else if (c->backend == BK_TCP && c->tcp) tcpser_write(c->tcp, out);
        c->sent++;
    }
    // receiver: a character from the PC is on the line for one frame before RxRDY, the next one only after the Z80
    // read it
    if (c->rx_busy && (int32_t)(now - c->rx_done) >= 0) {
        c->rx_busy = false;
        dpi_lock(&lock);
        c->oe = c->rxrdy;
        c->rx_data = c->rx_shift & dmask;
        c->rxrdy = true;
        dpi_unlock(&lock);
        c->received++;
    }
    if (!c->rx_busy && (c->cmd & CMD_RXE) && !c->rxrdy) {
        int b = c->backend == BK_USB ? usb_serial_read() : (c->backend == BK_TCP && c->tcp) ? tcpser_read(c->tcp) : -1;
        if (b >= 0) {
            c->rx_shift = (uint8_t)b;
            c->rx_busy = true;
            uint32_t start = (int32_t)(now - c->rx_ready) > 0 ? now : c->rx_ready;
            c->rx_done = start + char_us(c);
            c->rx_ready = c->rx_done;
        }
    }
}

void dsp1_poll(void) {
    if (!on) return;
    for (int i = 0; i < 2; i++) {
        if (!ch[i].on) continue;
        run(&ch[i], i);
        if (ch[i].tcp) tcpser_poll(ch[i].tcp);
    }
}

void dsp1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    for (int i = 0; i < 2; i++) uart_reset(&ch[i]);
    mask = 0;
    dpi_unlock(&lock);
}

// ---- configuration ----

// SA1: "X0"-style choice of a function whose low output is lo (0 channel 2, 1 channel 1, 2 mask); -1 = none
static int low_digit(const char *v, int lo) {          // "X8" -> 8 if it is one of the two outputs, else -2
    if (!strcasecmp(v, "none")) return -1;
    if ((v[0] | 0x20) != 'x' || !v[1] || v[2]) return -2;
    int d = v[1] >= 'A' ? (v[1] | 0x20) - 'a' + 10 : v[1] - '0';
    return d == 2 * lo || d == 2 * lo + 8 ? d : -2;
}

static int sa1(const char *key, const char *def, int lo) {
    char v[16];
    if (!config_get(SECTION, key, v, sizeof(v)) || !v[0]) return low_digit(def, lo);
    int d = low_digit(v, lo);
    if (d != -2) return d;
    config_log("DPI.INI [" SECTION "] %s=%s: X%X, X%X or none, %s kept", key, v, 2 * lo, 2 * lo + 8, def);
    return low_digit(def, lo);
}

static void config_backend(chan_t *c, const char *key) {
    static char v[40];
    c->backend = BK_NONE;
    if (!config_get(SECTION, key, v, sizeof(v)) || !v[0] || !strcasecmp(v, "none")) return;
    if (!strcasecmp(v, "usb")) {
        if (usb_serial_claim("DSP-1")) {
            static char what[24];
            snprintf(what, sizeof(what), "DSP-1 %s, %02Xh", c->name, c->port);
            usb_serial_describe(what);
            c->backend = BK_USB;
        } else config_log("DPI.INI [" SECTION "] %s=usb: the USB serial port is taken (%s)", key, usb_serial_owner());
        return;
    }
    uint32_t n;
    char *colon = strchr(v, ':');
    if (colon && config_num(colon + 1, 65535, &n) && n &&
        (!strncasecmp(v, "telnet:", 7) || !strncasecmp(v, "raw:", 4))) {
        c->backend = BK_TCP;
        c->tcp_port = (uint16_t)n;
        c->telnet = (v[0] | 0x20) == 't';
        return;
    }
    config_log("DPI.INI [" SECTION "] %s=%s: usb, telnet:port, raw:port or none", key, v);
}

bool dsp1_init(void) {
    char v[16];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "DSP-1")) {
        config_log("DPI.INI [" SECTION "] type=%s: DSP-1, card off", v);
        return false;
    }
    if (config_get(SECTION, "high", v, sizeof(v)) && config_num(v, 15, &n)) high = (uint8_t)(n << 4);
    int sel[3] = {sa1("ch2", "X8", 0), sa1("ch1", "XA", 1), sa1("mask", "XC", 2)};
    static const char *const names[2] = {"X2", "X3"};
    static const char *const rate_keys[2] = {"rate_x2", "rate_x3"}, *const bk_keys[2] = {"backend_x2", "backend_x3"};
    cts_follows = config_get(SECTION, "cts", v, sizeof(v)) && !strcasecmp(v, "connected");
    for (int i = 0; i < 2; i++) {
        chan_t *c = &ch[i];
        c->name = names[i];
        uart_reset(c);
        if (sel[i] < 0) continue;
        c->on = true;
        c->port = (uint8_t)(high | sel[i]);
        if (config_get(SECTION, rate_keys[i], v, sizeof(v)) && config_num(v, 6, &n)) c->rate = (int)n;
        config_backend(c, bk_keys[i]);
    }
    mask_port = sel[2] < 0 ? 0 : (uint8_t)(high | sel[2]);
    on = true;
    for (int i = 0; i < 2; i++) {
        chan_t *c = &ch[i];
        if (!c->on) continue;
        if (c->backend == BK_USB) usb_serial_start();
        if (c->backend == BK_TCP) c->tcp = tcpser_open(c->tcp_port, c->telnet);
        devio_map(c->port, (uint8_t)(c->port + 1), dsp_read, dsp_write, DEVIO_WRITE_WAIT);
        config_log("DSP-1 %s on %02Xh-%02Xh, %lu Bd at x16, PC side %s %u", c->name, c->port, c->port + 1,
                   (unsigned long)((c->rate >= 6 ? 3200u : 153600u >> c->rate) / 16),
                   c->backend == BK_USB ? "USB serial" : c->backend == BK_TCP ? (c->telnet ? "telnet port" : "raw TCP port")
                                                                              : "none", c->tcp_port);
    }
    if (sel[2] >= 0) devio_map(mask_port, mask_port, dsp_read, dsp_write, DEVIO_WRITE_WAIT);
    return true;
}

void dsp1_print(void) {
    if (!on) return;
    uint8_t first = ch[0].on ? ch[0].port : ch[1].port;
    if (ch[1].on && ch[1].port < first) first = ch[1].port;
    sh_head("DSP-1", "%02Xh-%02Xh", first, mask_port ? mask_port : first + 3);
    for (int i = 0; i < 2; i++) {
        chan_t *c = &ch[i];
        if (!c->on) continue;
        char label[12], s[48];
        snprintf(label, sizeof(label), "%s %02Xh", c->name, c->port);
        if (c->backend == BK_USB) snprintf(s, sizeof(s), "to the second USB COM port%s", connected(c) ? " (open)" : "");
        else if (c->backend == BK_TCP) snprintf(s, sizeof(s), "to %s port %u%s", c->telnet ? "telnet" : "TCP", c->tcp_port,
                                                connected(c) ? " (connected)" : "");
        else snprintf(s, sizeof(s), "not connected");
        sh_line(label, "%s, %lu B sent, %lu B received", s, (unsigned long)c->sent, (unsigned long)c->received);
        if (sh_detail()) {
            snprintf(label, sizeof(label), "%s 8251", c->name);
            sh_line(label, "mode %02X, command %02X, %s", c->mode, c->cmd, cts[i] ? "CTS ready" : "CTS not ready");
        }
    }
    if (mask_port && sh_detail()) sh_line("mask", "%02Xh: %X (INT0 not emulated)", mask_port, mask);
}
