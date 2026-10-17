// Repository API, NET commands A0h-A9h (step 14c): network play through a relay, compatible with MZPico and the
// Unicard branch net-bombernet (docs/net.md). The relay is reached by WebSocket (ws://api.mzpico.com/net, as MZPico)
// or by TCP with JSON lines (BomberNet relay/relay.py, as the Unicard).
//
// Everything runs on core 0: the commands come through repo_service(), the relay lines are handled in the lwIP
// callbacks (async context; the commands take cyw43_arch_lwip_begin, so both never run at once). CREATE and JOIN
// answer 'pending'; netgame_poll() in the main loop ends them with repo_complete().
// Avoided faults of MZPico (docs/net.md): LEAVE sends 'leave' before closing, a timeout of 10 s also after the
// socket is open, incoming lines are handled at once (no queue to overflow), state cleared on close and reset,
// slots/bytes of CREATE kept as a fallback, relay values clamped, RECV and settings padded with zeros.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/rand.h"
#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "repo.h"
#include "repo_fs.h"
#include "wifi.h"
#include "netgame.h"
#include "shell.h"

enum { S_NOLINK, S_READY, S_IN_ROOM, S_RUNNING, S_DESYNC, S_DROPPED, S_SPECTATOR };
enum { E_BUILD = 6, E_ROOM = 7, E_NOROOM = 8, E_NOLINK = 9, E_PARAM = 10, E_FULL = 11 };
enum { L_CLOSED, L_RESOLVING, L_CONNECTING, L_HANDSHAKE, L_OPEN };

#define WINDOW 128
#define MSGQ 4
#define PENDING_TIMEOUT_US 10000000u

// ---- configuration (step 15 reads it from /DPI/DPI.INI [net]) ----
static char relay_host[64] = "api.mzpico.com";
static uint16_t relay_port = 80;
static bool relay_ws = true;                    // false: TCP JSON lines (relay.py, port 8766)

// ---- game state ----
static uint8_t gstate;                          // S_*: S_NOLINK stands for "nothing yet" too
static uint8_t slot = 0xFF, slots, nbytes, members, ready_mask, last_error;
static uint8_t settings_len, settings[16];
static char code[8];
static uint16_t seed, start_frame, mask;
static bool started;
static uint16_t base;                           // first frame not yet complete
static uint8_t have[WINDOW];                    // bit per slot: input present
static uint8_t data[WINDOW][4][4];
static struct { uint8_t from, len, d[32]; } msgq[MSGQ];
static uint8_t mq_head, mq_n;

// ---- pending CREATE / JOIN ----
static uint8_t pend_cmd;                        // 0, A1h or A2h
static uint32_t pend_since;
static volatile bool pend_done;
static uint8_t pend_err;
static uint8_t pend_out[24];
static uint16_t pend_len;

// ---- the link ----
static struct tcp_pcb *pcb;
static uint8_t link;
static char path[96];                           // WebSocket path with the query (game, create or code)
static char first_line[200];                    // create/join, sent as soon as the link is open
static ip_addr_t relay_ip;
static char line[256];                          // incoming line being collected
static uint16_t line_len;
static uint8_t hdr[14], hdr_n;                  // WebSocket frame header being collected
static uint32_t pay_left;
static uint8_t opcode;
static bool hs_body;                            // WebSocket: past the HTTP headers
static char hs_tail[4];
static uint8_t ping_buf[126];
static uint8_t ping_n;

static bool linked(void) {
    return wifi_state() == WIFI_CONNECTED && relay_host[0];
}

// ---- small helpers ----

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static int unhex(const char *h, uint8_t *out, int max) {
    int n = 0;
    while (n < max && hexval(h[0]) >= 0 && hexval(h[1]) >= 0) {
        out[n++] = (uint8_t)(hexval(h[0]) * 16 + hexval(h[1]));
        h += 2;
    }
    return n;
}

static void tohex(const uint8_t *d, int n, char *out) {
    static const char x[] = "0123456789abcdef";
    for (int i = 0; i < n; i++) {
        *out++ = x[d[i] >> 4];
        *out++ = x[d[i] & 15];
    }
    *out = 0;
}

// value of "key" in a JSON line, spaces allowed around ':' (relay.py writes them, Cloudflare does not)
static const char *json_val(const char *l, const char *key) {
    char k[24];
    snprintf(k, sizeof(k), "\"%s\"", key);
    const char *p = strstr(l, k);
    if (!p) return NULL;
    p += strlen(k);
    while (*p == ' ') p++;
    if (*p != ':') return NULL;
    p++;
    while (*p == ' ') p++;
    return p;
}

static bool json_int(const char *l, const char *key, long *v) {
    const char *p = json_val(l, key);
    if (!p || (*p != '-' && (*p < '0' || *p > '9'))) return false;
    *v = strtol(p, NULL, 10);
    return true;
}

static bool json_str(const char *l, const char *key, char *out, size_t size) {
    const char *p = json_val(l, key);
    if (!p || *p != '"') return false;
    p++;
    size_t n = 0;
    while (*p && *p != '"' && n + 1 < size) out[n++] = *p++;
    out[n] = 0;
    return true;
}

static bool json_true(const char *l, const char *key) {
    const char *p = json_val(l, key);
    return p && strncmp(p, "true", 4) == 0;
}

// ---- the window of frames ----

static void window_reset(uint16_t from) {
    base = from;
    memset(have, 0, sizeof(have));
}

static void store_input(uint16_t frame, uint8_t s, const uint8_t *d, uint8_t n) {
    if (s >= 4 || (uint16_t)(frame - base) >= WINDOW || frame < base) return;
    uint8_t i = frame % WINDOW;
    memcpy(data[i][s], d, n > 4 ? 4 : n);
    have[i] |= (uint8_t)(1u << s);
}

static uint16_t full_mask(void) {
    return mask ? mask : (uint16_t)((1u << slots) - 1u);
}

static uint16_t avail_frame(void) {             // last frame complete for all slots, FFFFh = none
    if (!started || !full_mask()) return 0xFFFF;    // no game (slots 0 would make every frame "complete")
    while (base != 0xFFFF && (have[base % WINDOW] & full_mask()) == full_mask()) {
        have[base % WINDOW] = 0;
        base++;
    }
    return base == 0 ? 0xFFFF : (uint16_t)(base - 1);
}

// ---- pending CREATE / JOIN ----

static void pend_finish(uint8_t err, const uint8_t *out, uint16_t len) {
    if (!pend_cmd) return;
    pend_cmd = 0;
    pend_err = err;
    pend_len = len;
    if (len) memcpy(pend_out, out, len);
    pend_done = true;                           // netgame_poll() hands it to the repository (not from here)
}

// ---- sending ----

static void link_lost(void);

static uint32_t sent_lines, send_fails;         // diagnostics (ngame)
static uint32_t cmd_count[10];                  // NET commands A0h-A9h from the Z80

// The whole message in one tcp_write: two writes could send the WebSocket header without its payload when the
// second one finds no memory, and the relay would read the rest of the stream wrong.
static bool send_raw(const void *d, uint16_t n) {
    if (!pcb || tcp_sndbuf(pcb) < n || tcp_sndqueuelen(pcb) >= TCP_SND_QUEUELEN) return false;
    if (tcp_write(pcb, d, n, TCP_WRITE_FLAG_COPY) != ERR_OK) return false;
    return true;
}

// one line of JSON to the relay; false if it does not fit now (nothing is sent then)
static bool send_line(const char *l) {
    static uint8_t buf[8 + 256];
    uint16_t n = (uint16_t)strlen(l), len = 0;
    if (link != L_OPEN || !pcb) return false;
    if (n > 255) n = 255;
    if (!relay_ws) {
        memcpy(buf, l, n);
        buf[n] = '\n';
        len = (uint16_t)(n + 1);
    } else {
        buf[len++] = 0x81;                      // FIN, text
        if (n < 126) {
            buf[len++] = (uint8_t)(0x80 | n);
        } else {
            buf[len++] = 0x80 | 126;
            buf[len++] = (uint8_t)(n >> 8);
            buf[len++] = (uint8_t)n;
        }
        uint32_t m = get_rand_32();
        uint8_t mk[4] = {(uint8_t)m, (uint8_t)(m >> 8), (uint8_t)(m >> 16), (uint8_t)(m >> 24)};
        memcpy(buf + len, mk, 4);
        len += 4;
        for (uint16_t i = 0; i < n; i++) buf[len++] = (uint8_t)l[i] ^ mk[i & 3];
    }
    if (!send_raw(buf, len)) {
        send_fails++;
        return false;
    }
    sent_lines++;
    tcp_output(pcb);
    return true;
}

static void send_pong(void) {
    uint8_t h[6 + sizeof(ping_buf)];
    uint32_t m = get_rand_32();
    h[0] = 0x8A;                                // FIN, pong
    h[1] = (uint8_t)(0x80 | ping_n);
    memcpy(h + 2, &m, 4);
    for (uint8_t i = 0; i < ping_n; i++) h[6 + i] = ping_buf[i] ^ h[2 + (i & 3)];
    if (pcb && tcp_sndbuf(pcb) >= 6u + ping_n) {
        send_raw(h, (uint16_t)(6 + ping_n));
        tcp_output(pcb);
    }
}

// ---- incoming lines from the relay ----

static void handle_line(const char *l) {
    char op[16];
    long v;
    if (!json_str(l, "op", op, sizeof(op))) return;
    if (!strcmp(op, "room")) {
        long sl = 0;
        json_int(l, "slot", &sl);
        if (json_int(l, "slots", &v) && v >= 1 && v <= 4) slots = (uint8_t)v;
        if (json_int(l, "bytes", &v) && v >= 1 && v <= 4) nbytes = (uint8_t)v;
        char hex[40] = "";
        memset(settings, 0, sizeof(settings));
        settings_len = 0;
        if (json_str(l, "settings", hex, sizeof(hex))) settings_len = (uint8_t)unhex(hex, settings, 16);
        char c[8] = "";
        if (json_str(l, "code", c, sizeof(c))) strncpy(code, c, sizeof(code) - 1);
        bool spect = sl < 0 || json_true(l, "spectator");
        slot = spect ? 0xFF : (uint8_t)sl;
        gstate = spect ? S_SPECTATOR : S_IN_ROOM;
        members = 1;
        ready_mask = 0;
        started = false;
        mask = 0;
        window_reset(0);
        if (pend_cmd == 0xA1) {
            uint8_t out[6] = {0, 0, 0, 0, 0x0D, slot};
            memcpy(out, code, 4);
            pend_finish(0, out, 6);
        } else if (pend_cmd == 0xA2) {
            uint8_t out[20] = {slot, slots, nbytes, settings_len};
            memcpy(out + 4, settings, 16);
            pend_finish(0, out, 20);
        }
    } else if (!strcmp(op, "members")) {
        if (json_int(l, "count", &v)) members = (uint8_t)v;
        if (json_int(l, "ready", &v)) ready_mask = (uint8_t)v;
    } else if (!strcmp(op, "start")) {
        if (json_int(l, "seed", &v)) seed = (uint16_t)v;
        start_frame = json_int(l, "frame", &v) ? (uint16_t)v : 0;
        mask = json_int(l, "mask", &v) ? (uint16_t)v : 0;
        started = true;
        window_reset(start_frame);
        if (gstate != S_SPECTATOR) gstate = S_RUNNING;
    } else if (!strcmp(op, "input")) {
        long f, s;
        char hex[16];
        uint8_t d[4] = {0};
        if (json_int(l, "frame", &f) && json_int(l, "slot", &s) && json_str(l, "data", hex, sizeof(hex))) {
            store_input((uint16_t)f, (uint8_t)s, d, (uint8_t)unhex(hex, d, 4));
        }
    } else if (!strcmp(op, "desync")) {
        gstate = S_DESYNC;
    } else if (!strcmp(op, "dropped")) {
        gstate = S_DROPPED;
        started = false;
    } else if (!strcmp(op, "msg")) {
        long from = -1;
        char hex[70];
        json_int(l, "from", &from);
        if (mq_n < MSGQ && json_str(l, "data", hex, sizeof(hex))) {
            uint8_t i = (uint8_t)((mq_head + mq_n) % MSGQ);
            memset(&msgq[i], 0, sizeof(msgq[i]));
            msgq[i].from = from < 0 ? 0xFF : (uint8_t)from;
            msgq[i].len = (uint8_t)unhex(hex, msgq[i].d, 32);
            mq_n++;
        }
    } else if (!strcmp(op, "error")) {
        if (json_int(l, "code", &v)) last_error = (uint8_t)v;
        if (pend_cmd) pend_finish(last_error ? last_error : E_ROOM, NULL, 0);
    }
}

static void line_byte(uint8_t c) {
    if (c == '\n' || c == '\r') {
        if (line_len) {
            line[line_len] = 0;
            handle_line(line);
            line_len = 0;
        }
    } else if (line_len < sizeof(line) - 1) {
        line[line_len++] = (char)c;
    }
}

// WebSocket from the server: frames are not masked; text = one JSON message, ping -> pong, close -> lost
static void ws_byte(uint8_t c) {
    if (pay_left == 0 && hdr_n < 2) {
        hdr[hdr_n++] = c;
        if (hdr_n < 2) return;
        opcode = hdr[0] & 0x0F;
        uint8_t l7 = hdr[1] & 0x7F;
        if (l7 < 126) {
            pay_left = l7;
            hdr_n = 0;
            if (pay_left == 0) {
                if (opcode == 9) { ping_n = 0; send_pong(); }
                if (opcode == 8) link_lost();
            }
            ping_n = 0;
            return;
        }
        if (l7 == 127) {                        // 64-bit lengths: never sent by the relays, give up the link
            link_lost();
            return;
        }
        return;                                 // 126: two length bytes follow
    }
    if (pay_left == 0 && hdr_n >= 2) {
        hdr[hdr_n++] = c;
        if (hdr_n < 4) return;
        pay_left = (uint32_t)(hdr[2] << 8 | hdr[3]);
        hdr_n = 0;
        ping_n = 0;
        return;
    }
    pay_left--;
    if (opcode == 1 || opcode == 0) {
        line_byte(c);
        if (pay_left == 0) line_byte('\n');     // the end of a text frame ends the JSON message
    } else if (opcode == 9) {
        if (ping_n < sizeof(ping_buf)) ping_buf[ping_n++] = c;
        if (pay_left == 0) send_pong();
    } else if (opcode == 8 && pay_left == 0) {
        link_lost();
    }
}

// ---- the link ----

static void close_pcb(void) {
    if (pcb) {
        tcp_arg(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_err(pcb, NULL);
        if (tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
        pcb = NULL;
    }
    link = L_CLOSED;
    line_len = 0;
    hdr_n = 0;
    pay_left = 0;
}

static void link_lost(void) {
    close_pcb();
    if (gstate >= S_IN_ROOM || pend_cmd) {
        last_error = E_NOLINK;                  // not after 'error': the relay closes then, its code stays
    }
    if (gstate >= S_IN_ROOM) gstate = S_DROPPED;
    if (pend_cmd) pend_finish(E_NOLINK, NULL, 0);
}

static void link_open(void) {
    link = L_OPEN;
    send_line(first_line);
}

static err_t on_recv(void *arg, struct tcp_pcb *p_pcb, struct pbuf *p, err_t err) {
    (void)arg;
    (void)err;
    if (!p) {
        pcb = NULL;                             // the relay closed; lwIP frees the pcb after we close it
        tcp_arg(p_pcb, NULL);
        tcp_recv(p_pcb, NULL);
        tcp_err(p_pcb, NULL);
        tcp_close(p_pcb);
        link_lost();
        return ERR_OK;
    }
    for (struct pbuf *q = p; q; q = q->next) {
        const uint8_t *d = (const uint8_t *)q->payload;
        for (uint16_t i = 0; i < q->len; i++) {
            if (link == L_HANDSHAKE) {          // HTTP answer: "HTTP/1.1 101" ... "\r\n\r\n"
                if (!hs_body) {
                    if (line_len < 12) line[line_len++] = (char)d[i];
                    if (line_len == 12) {
                        line[12] = 0;
                        if (strncmp(line, "HTTP/1.1 101", 12) != 0) {
                            tcp_recved(p_pcb, p->tot_len);
                            pbuf_free(p);
                            link_lost();        // the relay refused the WebSocket
                            return ERR_OK;
                        }
                        hs_body = true;
                    }
                }
                memmove(hs_tail, hs_tail + 1, 3);
                hs_tail[3] = (char)d[i];
                if (hs_body && memcmp(hs_tail, "\r\n\r\n", 4) == 0) {
                    line_len = 0;
                    link_open();
                }
            } else if (link == L_OPEN) {
                if (relay_ws) ws_byte(d[i]); else line_byte(d[i]);
                if (link != L_OPEN) break;      // lost while handling this data
            }
        }
        if (link == L_CLOSED) break;
    }
    if (pcb) tcp_recved(p_pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)arg;
    (void)err;
    pcb = NULL;                                 // already freed by lwIP
    link_lost();
}

static err_t on_connected(void *arg, struct tcp_pcb *p_pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK) {
        link_lost();
        return ERR_OK;
    }
    if (!relay_ws) {
        link_open();
        return ERR_OK;
    }
    // WebSocket handshake; the answer's Sec-WebSocket-Accept is not checked (as MZPico)
    uint8_t key[16];
    for (int i = 0; i < 16; i += 4) {
        uint32_t r = get_rand_32();
        memcpy(key + i, &r, 4);
    }
    static const char b64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    char k[25];
    int o = 0;
    for (int i = 0; i < 15; i += 3) {
        uint32_t t = (uint32_t)key[i] << 16 | key[i + 1] << 8 | key[i + 2];
        k[o++] = b64[t >> 18];
        k[o++] = b64[(t >> 12) & 63];
        k[o++] = b64[(t >> 6) & 63];
        k[o++] = b64[t & 63];
    }
    k[o++] = b64[key[15] >> 2];
    k[o++] = b64[(key[15] & 3) << 4];
    k[o++] = '=';
    k[o++] = '=';
    k[o] = 0;
    char req[320];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.1\r\nHost: %s\r\nUpgrade: websocket\r\nConnection: Upgrade\r\n"
                     "Sec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nUser-Agent: " DPI_BOARD_NAME "\r\n\r\n",
                     path, relay_host, k);
    link = L_HANDSHAKE;
    hs_body = false;
    line_len = 0;
    memset(hs_tail, 0, sizeof(hs_tail));
    tcp_write(p_pcb, req, (u16_t)n, TCP_WRITE_FLAG_COPY);
    tcp_output(p_pcb);
    return ERR_OK;
}

static void connect_ip(void) {
    pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) {
        link_lost();
        return;
    }
    tcp_nagle_disable(pcb);
    tcp_recv(pcb, on_recv);
    tcp_err(pcb, on_err);
    link = L_CONNECTING;
    if (tcp_connect(pcb, &relay_ip, relay_port, on_connected) != ERR_OK) {
        link_lost();
    }
}

static void on_dns(const char *name, const ip_addr_t *addr, void *arg) {
    (void)name;
    (void)arg;
    if (link != L_RESOLVING) return;
    if (!addr) {
        link_lost();
        return;
    }
    relay_ip = *addr;
    connect_ip();
}

// open a new link to the relay and send 'first' when it is open
static void link_start(const char *first) {
    close_pcb();
    strncpy(first_line, first, sizeof(first_line) - 1);
    link = L_RESOLVING;
    err_t e = dns_gethostbyname(relay_host, &relay_ip, on_dns, NULL);
    if (e == ERR_OK) {
        connect_ip();
    } else if (e != ERR_INPROGRESS) {
        link_lost();
    }
}

// LEAVE, a reset: 'leave' goes out before the socket is closed
static void leave(void) {
    if (link == L_OPEN && gstate >= S_IN_ROOM) {
        send_line("{\"op\":\"leave\"}");
    }
    close_pcb();
    gstate = S_NOLINK;
    slot = 0xFF;
    started = false;
    members = 0;
    ready_mask = 0;
    mask = 0;
    mq_n = 0;
}

// ---- the commands (core 0, from repo_service) ----

static void out8(repo_res_t *res, const uint8_t *d, uint16_t n) {
    memcpy(res->data, d, n);
    res->out_len = n;
}

void repo_netgame_execute(const repo_req_t *r, repo_res_t *res) {
    const uint8_t *p = r->param;
    char l[200];
    cyw43_arch_lwip_begin();
    // a new command: the Z80 does not wait for an older CREATE/JOIN any more. Taken here, not only in
    // netgame_poll(), so that an old cancel or an old result can not end the command started now. The cancelled
    // CREATE/JOIN closes its link: a 'room' that comes later must not put the card in a room nobody asked for.
    if (repo_take_cancel() && (pend_cmd || pend_done)) leave();
    pend_cmd = 0;
    pend_done = false;
    if (r->cmd >= 0xA0 && r->cmd <= 0xA9) cmd_count[r->cmd - 0xA0]++;
    switch (r->cmd) {
    case 0xA0: {                                // STATUS
        uint16_t av = (gstate == S_RUNNING || gstate == S_SPECTATOR) ? avail_frame() : 0xFFFF;
        uint8_t fb = (av != 0xFFFF && av + 1 > start_frame) ? (uint8_t)(av + 1 - start_frame) : 0;
        uint8_t o[8] = {linked() ? (gstate == S_NOLINK ? S_READY : gstate) : S_NOLINK, slot, members, ready_mask, 0,
                        fb, mq_n, last_error};
        out8(res, o, 8);
        break;
    }
    case 0xA1: {                                // CREATE
        uint16_t game = (uint16_t)(p[0] | p[1] << 8), build = (uint16_t)(p[2] | p[3] << 8);
        if (p[4] < 1 || p[4] > 4 || p[5] < 1 || p[5] > 4) { res->err_code = E_PARAM; break; }
        if (!linked()) { last_error = E_NOLINK; res->err_code = E_NOLINK; break; }
        leave();
        slots = p[4];                           // kept: a relay that leaves them out of 'room' still works
        nbytes = p[5];
        uint8_t slen = p[6] > 16 ? 16 : p[6];
        char hex[40];
        tohex(p + 7, slen, hex);
        snprintf(path, sizeof(path), "/net?game=%u&create=1", game);
        snprintf(l, sizeof(l), "{\"op\":\"create\",\"game\":%u,\"build\":%u,\"slots\":%u,\"bytes\":%u,\"settings\":\"%s\"}",
                 game, build, p[4], p[5], hex);
        pend_cmd = 0xA1;
        pend_since = time_us_32();
        link_start(l);
        res->pending = true;
        break;
    }
    case 0xA2: {                                // JOIN
        uint16_t game = (uint16_t)(p[0] | p[1] << 8), build = (uint16_t)(p[2] | p[3] << 8);
        char c[8];
        size_t n = 0;
        for (const uint8_t *s = p + 4; *s; s++) {
            if (n == 7 || !((*s >= 'A' && *s <= 'Z') || (*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9'))) {
                n = 99;                         // 1-7 letters and digits (as the Unicard)
                break;
            }
            c[n++] = (char)((*s >= 'a' && *s <= 'z') ? *s - 32 : *s);
        }
        if (n == 0 || n > 7) { res->err_code = E_PARAM; break; }
        c[n] = 0;
        if (!linked()) { last_error = E_NOLINK; res->err_code = E_NOLINK; break; }
        leave();
        snprintf(path, sizeof(path), "/net?game=%u&code=%s", game, c);
        snprintf(l, sizeof(l), "{\"op\":\"join\",\"game\":%u,\"build\":%u,\"code\":\"%s\"}", game, build, c);
        pend_cmd = 0xA2;
        pend_since = time_us_32();
        link_start(l);
        res->pending = true;
        break;
    }
    case 0xA3:                                  // LEAVE
        if (gstate < S_IN_ROOM) { res->err_code = E_NOROOM; break; }
        leave();
        break;
    case 0xA4: {                                // READY
        if (gstate != S_IN_ROOM && gstate != S_RUNNING) { res->err_code = E_NOROOM; break; }
        snprintf(l, sizeof(l), "{\"op\":\"ready\",\"ready\":%u}", p[0] ? 1 : 0);
        send_line(l);
        uint8_t o[4] = {0xFF, 0xFF, 0xFF, 0xFF};
        if (started) {
            o[0] = (uint8_t)seed;
            o[1] = (uint8_t)(seed >> 8);
            o[2] = (uint8_t)start_frame;
            o[3] = (uint8_t)(start_frame >> 8);
        }
        out8(res, o, 4);
        break;
    }
    case 0xA5: {                                // SEND: frame, 4 bytes (nbytes used)
        if (gstate != S_RUNNING) { res->err_code = E_NOROOM; break; }
        uint16_t f = (uint16_t)(p[0] | p[1] << 8);
        char hex[12];
        tohex(p + 2, nbytes, hex);
        snprintf(l, sizeof(l), "{\"op\":\"input\",\"frame\":%u,\"data\":\"%s\"}", f, hex);
        if (!send_line(l)) { res->err_code = E_FULL; break; }
        store_input(f, slot, p + 2, nbytes);    // the relay does not send our own input back
        break;
    }
    case 0xA6: {                                // POLL: frame -> avail, slots x nbytes
        if (gstate != S_RUNNING && gstate != S_SPECTATOR) { res->err_code = E_NOROOM; break; }
        uint16_t f = (uint16_t)(p[0] | p[1] << 8), av = avail_frame();
        res->data[0] = (uint8_t)av;
        res->data[1] = (uint8_t)(av >> 8);
        uint16_t n = 2;
        bool ok = av != 0xFFFF && f <= av && (uint16_t)(f + WINDOW) > base;
        for (uint8_t s = 0; s < slots; s++) {
            for (uint8_t b = 0; b < nbytes; b++) res->data[n++] = ok ? data[f % WINDOW][s][b] : 0;
        }
        res->out_len = n;
        break;
    }
    case 0xA7:                                  // HASH
        if (gstate != S_RUNNING) { res->err_code = E_NOROOM; break; }
        snprintf(l, sizeof(l), "{\"op\":\"hash\",\"frame\":%u,\"hash\":%u}", p[0] | p[1] << 8, p[2] | p[3] << 8);
        send_line(l);
        break;
    case 0xA8: {                                // MSG: to, length, 32 bytes
        if (gstate < S_IN_ROOM) { res->err_code = E_NOROOM; break; }
        char hex[70];
        tohex(p + 2, p[1] > 32 ? 32 : p[1], hex);
        snprintf(l, sizeof(l), "{\"op\":\"msg\",\"to\":%d,\"data\":\"%s\"}", p[0] == 0xFF ? -1 : p[0], hex);
        send_line(l);
        break;
    }
    case 0xA9: {                                // RECV -> from, length, 32 bytes
        uint8_t o[34];
        memset(o, 0, sizeof(o));
        o[0] = 0xFF;
        if (mq_n) {
            o[0] = msgq[mq_head].from;
            o[1] = msgq[mq_head].len;
            memcpy(o + 2, msgq[mq_head].d, 32);
            mq_head = (uint8_t)((mq_head + 1) % MSGQ);
            mq_n--;
        }
        out8(res, o, 34);
        break;
    }
    default:
        res->err_code = REPO_ERR_NOT_IMPLEMENTED;
    }
    cyw43_arch_lwip_end();
}

// INFO byte 3 bit 08h: NET is here (repo.c has a weak default 0)
uint8_t repo_net_features(void) {
    return 0x08;
}

void netgame_poll(void) {
    bool done = false, cancel = repo_take_cancel();
    uint8_t err = 0, out[24];
    uint16_t len = 0;
    cyw43_arch_lwip_begin();
    if (cancel && (pend_cmd || pend_done)) {    // the Z80 started another command: the result is not wanted,
        pend_cmd = 0;                           // and the link of the cancelled CREATE/JOIN is closed
        pend_done = false;
        leave();
    }
    if (pend_cmd && time_us_32() - pend_since > PENDING_TIMEOUT_US) {
        close_pcb();                            // no answer in 10 s (MZPico waited for ever once the socket was open)
        last_error = E_NOLINK;
        pend_finish(E_NOLINK, NULL, 0);
    }
    if (pend_done) {
        pend_done = false;
        done = true;
        err = pend_err;
        len = pend_len;
        memcpy(out, pend_out, len);
    }
    cyw43_arch_lwip_end();
    if (done) {
        repo_complete(err, out, len);           // outside the lwIP lock: repo_complete takes the repository lock
    }
}

void repo_netgame_reset(void) {
    netgame_reset();
}

void netgame_reset(void) {
    if (!pend_cmd && !pend_done && link == L_CLOSED && gstate == S_NOLINK) {
        last_error = 0;                         // nothing open: no lwIP lock (none before wifi_init, or no Wi-Fi)
        return;
    }
    cyw43_arch_lwip_begin();
    pend_cmd = 0;
    pend_done = false;
    leave();
    last_error = 0;
    cyw43_arch_lwip_end();
    repo_complete(0, NULL, 0);                  // a reset during CREATE/JOIN: the status leaves IN_PROGRESS
}

void netgame_config(const char *host, uint16_t port, bool websocket) {
    netgame_reset();                            // a room on the old relay is left
    strncpy(relay_host, host, sizeof(relay_host) - 1);
    relay_port = port;
    relay_ws = websocket;
}

void netgame_print(void) {
    static const char *const names[] = {"no connection", "connected to the relay", "in a room", "playing",
                                        "desync", "dropped", "watching"};
    sh_head("NET", "%s", gstate <= S_SPECTATOR ? names[gstate] : "?");
    sh_line("relay", "%s:%u (%s)", relay_host, relay_port, relay_ws ? "WebSocket" : "TCP lines");
    if (code[0]) {
        sh_line("room", "%s, slot %u of %u, %u members, ready %02X", code, slot, slots, members, ready_mask);
    }
    if (last_error) sh_line("error", "%s%u%s (the last one)", sh_red(), last_error, sh_off());
    sh_line("messages", "%lu sent, %lu not sent (no room)", (unsigned long)sent_lines, (unsigned long)send_fails);
    if (sh_detail()) {
        sh_line("frames", "%u bytes, seed %u, avail %u, link %u", nbytes, seed, avail_frame(), link);
        char b[120];
        size_t o = 0;
        for (int i = 0; i < 10; i++) o += (size_t)snprintf(b + o, sizeof(b) - o, "%s%lu", i ? " " : "", (unsigned long)cmd_count[i]);
        sh_line("A0h-A9h", "%s", b);
    }
}
