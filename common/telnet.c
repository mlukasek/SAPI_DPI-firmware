// The DPI console over telnet, see telnet.h. The connection is common/tcpser (telnet mode: the client is told
// WILL ECHO and WILL SGA, so it sends every key at once and does not echo); the shell gets it as a terminal.

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "tcpser.h"
#include "shell.h"
#include "config.h"
#include "board.h"
#include "telnet.h"

static tcpser_t *srv;
static sh_term_t *term;
static uint16_t port;
static enum { S_NONE, S_PASSWORD, S_IN } st;
static char pw[64];
static size_t pw_n;
static int tries;
static bool was_connected;
static uint32_t client_seen;            // tcpser_clients of the client being served

static void out(const char *b, int n) {
    for (int i = 0; i < n; i++) {
        uint32_t t0 = time_us_32();
        while (!tcpser_write(srv, (uint8_t)b[i])) {     // the ring is full: send, wait for the network a little
            tcpser_poll(srv);
            if (time_us_32() - t0 > 500000u) return;    // the client does not read: the rest is lost
        }
    }
}

static void say(const char *s) {
    out(s, (int)strlen(s));
    tcpser_poll(srv);
}

static int getc_(void) {
    return st == S_IN ? tcpser_read(srv) : -1;
}

static bool connected(void) {
    return st == S_IN && tcpser_connected(srv);
}

static const sh_io_t io = {out, getc_, connected};

void telnet_init(void) {
    char v[16];
    uint32_t n = 23;
    if (config_get("console", "telnet", v, sizeof(v)) && v[0] && !config_num(v, 65535, &n)) {
        config_problem("DPI.INI [console] telnet=%s: a port or 0, 23 kept", v);
        n = 23;
    }
    port = (uint16_t)n;
    if (!port || !config_tcp_port(port, "the telnet console ([console] telnet)")) return;
    term = shell_term(&io);
    srv = term ? tcpser_open(port, true) : NULL;
    if (!srv) config_problem("telnet console: port %u could not be opened", port);
}

uint16_t telnet_port(void) {
    return srv ? port : 0;
}

bool telnet_connected(void) {
    return srv && connected();
}

// the password, before the shell gets the connection (nothing is echoed)
static void password_key(int c) {
    if (c == '\r' || c == '\n') {
        if (!pw_n && c == '\n') return;                 // the LF of CR LF
        pw[pw_n] = 0;
        bool ok = config_password_ok(pw);
        memset(pw, 0, sizeof(pw));
        pw_n = 0;
        if (ok) {
            say("\r\n");
            st = S_IN;
        } else if (++tries >= 3) {
            say("\r\nwrong password\r\n");
            st = S_NONE;                                // stays so until the client goes
        } else {
            say("\r\nwrong password\r\nPassword: ");
        }
    } else if ((c == 0x7F || c == '\b') && pw_n) {
        pw_n--;
    } else if (c >= ' ' && pw_n < sizeof(pw) - 1) {
        pw[pw_n++] = (char)c;
    }
}

void telnet_poll(void) {
    if (!srv) return;
    bool c = tcpser_connected(srv);
    uint32_t n = tcpser_clients(srv);
    if (c && was_connected && n != client_seen) {       // a new client took the line at once: the old session ends
        st = S_NONE;                                    // first (the shell sees it gone: expert off, the password
        was_connected = false;                          // asked again), then the new one is greeted
        shell_term_poll(term);
    }
    if (c) client_seen = n;
    if (c && !was_connected) {                          // a new client
        tries = 0;
        pw_n = 0;
        if (config_password_set()) {
            st = S_PASSWORD;
            say(DPI_BOARD_NAME " console\r\nPassword: ");
        } else {
            st = S_IN;
        }
    }
    if (!c) st = S_NONE;
    was_connected = c;
    if (st == S_PASSWORD) {
        int k;
        while (st == S_PASSWORD && (k = tcpser_read(srv)) >= 0) password_key(k);
    }
    shell_term_poll(term);                              // also when nobody is in: notices the end of a session
    tcpser_poll(srv);
}

const char *telnet_peer(void) {
    return srv ? tcpser_peer(srv) : "";
}
