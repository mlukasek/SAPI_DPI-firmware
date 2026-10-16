// A small HTTP/1.0 server, see web.h. lwIP raw API with cyw43_arch threadsafe background: the callbacks run in
// the lwIP context on core 0 and only collect bytes; the main loop takes the lwIP lock (cyw43_arch_lwip_begin)
// whenever it looks at a connection.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "web.h"

typedef enum { C_FREE, C_READ, C_READY, C_SEND } cstate_t;

typedef struct {
    struct tcp_pcb *pcb;
    cstate_t st;
    char rx[WEB_REQ_MAX + 1];
    uint16_t rx_n;
    bool overflow;
    uint32_t t0;                        // ms: the connection came, or the answer started
    char hdr[256];
    uint16_t hdr_len;
    const uint8_t *body;                // NULL: the stream
    uint32_t body_len, total, written, acked;
    uint32_t gen;                       // which connection this is (the slot is used again)
} conn_t;

static struct tcp_pcb *listener;
static uint16_t port_;
static web_handler_t handler_;
static conn_t conns[WEB_CONNS];
static char resp_buf[WEB_RESP_MAX];
static int resp_owner = -1;             // the connection whose answer is in resp_buf
static uint32_t gens;

// the stream: body bytes [0, s_read) were read; the ring keeps those not yet acknowledged
static uint8_t s_buf[WEB_STREAM_BUF];
static int s_conn = -1;
static uint32_t s_gen, s_read;
static int (*s_readfn)(void *buf, uint32_t n);
static void (*s_done)(void);

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

// ---- lwIP context ----

static void forget(conn_t *c) {         // the pcb is gone or closed
    if (resp_owner == c - conns) resp_owner = -1;
    c->pcb = NULL;
    c->st = C_FREE;
}

static void close_conn(conn_t *c) {
    struct tcp_pcb *pcb = c->pcb;
    forget(c);
    if (!pcb) return;
    tcp_arg(pcb, NULL);
    tcp_recv(pcb, NULL);
    tcp_sent(pcb, NULL);
    tcp_err(pcb, NULL);
    if (tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
}

// the headers have ended and the body (Content-Length) is all here
static bool complete(conn_t *c) {
    char *end = strstr(c->rx, "\r\n\r\n");
    if (!end) return false;
    size_t head = (size_t)(end - c->rx) + 4, cl = 0;
    for (char *p = c->rx; p < end; p++) {
        if ((p == c->rx || p[-1] == '\n') && !strncasecmp(p, "Content-Length:", 15)) cl = strtoul(p + 15, NULL, 10);
    }
    if (head + cl > WEB_REQ_MAX) {
        c->overflow = true;
        return true;
    }
    return c->rx_n >= head + cl;
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    conn_t *c = arg;
    (void)err;
    if (!p) {                           // the client closed
        if (c) close_conn(c);
        else tcp_close(pcb);
        return ERR_OK;
    }
    if (c && c->st == C_READ) {
        for (struct pbuf *q = p; q; q = q->next) {
            uint16_t n = q->len;
            if (c->rx_n + n > WEB_REQ_MAX) {
                n = (uint16_t)(WEB_REQ_MAX - c->rx_n);
                c->overflow = true;
            }
            memcpy(c->rx + c->rx_n, q->payload, n);
            c->rx_n += n;
        }
        c->rx[c->rx_n] = 0;
        if (c->overflow || complete(c)) c->st = C_READY;
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static err_t on_sent(void *arg, struct tcp_pcb *pcb, u16_t len) {
    conn_t *c = arg;
    (void)pcb;
    if (c) {
        c->acked += len;
        c->t0 = now_ms();               // the time-out counts from the last progress
    }
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)err;
    if (arg) forget(arg);               // the pcb is freed already
}

static err_t on_accept(void *arg, struct tcp_pcb *pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !pcb) return ERR_VAL;
    conn_t *c = NULL;
    for (int i = 0; i < WEB_CONNS && !c; i++) {
        if (conns[i].st == C_FREE) c = &conns[i];
    }
    if (!c) {
        tcp_abort(pcb);
        return ERR_ABRT;
    }
    memset(c, 0, offsetof(conn_t, rx) + 1);
    c->pcb = pcb;
    c->st = C_READ;
    c->rx_n = 0;
    c->rx[0] = 0;
    c->overflow = false;
    c->t0 = now_ms();
    c->gen = ++gens;
    tcp_arg(pcb, c);
    tcp_recv(pcb, on_recv);
    tcp_sent(pcb, on_sent);
    tcp_err(pcb, on_err);
    tcp_nagle_disable(pcb);
    return ERR_OK;
}

bool web_init(uint16_t port, web_handler_t handler) {
    if (!port) return false;
    handler_ = handler;
    cyw43_arch_lwip_begin();
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb && tcp_bind(pcb, IP_ANY_TYPE, port) == ERR_OK) listener = tcp_listen_with_backlog(pcb, WEB_CONNS);
    else if (pcb) tcp_close(pcb);
    if (listener) tcp_accept(listener, on_accept);
    cyw43_arch_lwip_end();
    if (listener) port_ = port;
    return listener != NULL;
}

uint16_t web_port(void) {
    return port_;
}

bool web_streaming(void) {
    return s_conn >= 0;
}

// ---- the main loop ----

static int hex(int c) {
    return isdigit(c) ? c - '0' : (c | 0x20) >= 'a' && (c | 0x20) <= 'f' ? (c | 0x20) - 'a' + 10 : -1;
}

static void url_decode(const char *s, size_t n, char *out, size_t size) {
    size_t o = 0;
    for (size_t i = 0; i < n && o + 1 < size; i++) {
        if (s[i] == '%' && i + 2 < n && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
            out[o++] = (char)(hex(s[i + 1]) << 4 | hex(s[i + 2]));
            i += 2;
        } else {
            out[o++] = s[i] == '+' ? ' ' : s[i];
        }
    }
    out[o] = 0;
}

bool web_query(const char *q, const char *key, char *out, size_t size) {
    size_t kl = strlen(key);
    while (q && *q) {
        const char *amp = strchr(q, '&'), *end = amp ? amp : q + strlen(q);
        if ((size_t)(end - q) > kl && !strncmp(q, key, kl) && q[kl] == '=') {
            url_decode(q + kl + 1, (size_t)(end - q - kl - 1), out, size);
            return true;
        }
        q = amp ? amp + 1 : NULL;
    }
    out[0] = 0;
    return false;
}

static bool parse(conn_t *c, web_req_t *r) {
    memset(r, 0, sizeof(*r));
    char *end = strstr(c->rx, "\r\n\r\n");
    char *sp1 = strchr(c->rx, ' ');
    if (!end || !sp1 || sp1 - c->rx >= (int)sizeof(r->method)) return false;
    memcpy(r->method, c->rx, (size_t)(sp1 - c->rx));
    char *target = sp1 + 1, *sp2 = strchr(target, ' ');
    if (!sp2 || sp2 > end) return false;
    char *qm = memchr(target, '?', (size_t)(sp2 - target));
    url_decode(target, (size_t)((qm ? qm : sp2) - target), r->path, sizeof(r->path));
    if (qm) snprintf(r->query, sizeof(r->query), "%.*s", (int)(sp2 - qm - 1), qm + 1);
    for (char *p = strstr(c->rx, "\r\n") + 2; p < end; p = strstr(p, "\r\n") + 2) {
        if (!strncasecmp(p, "X-Password:", 11)) {
            char *v = p + 11;
            while (*v == ' ') v++;
            char *e = strstr(v, "\r\n");
            snprintf(r->password, sizeof(r->password), "%.*s", (int)(e - v), v);
        } else if (!strncasecmp(p, "X-DPI:", 6)) {
            r->x_dpi = true;
        }
    }
    r->body = end + 4;
    r->body_len = c->rx_n - (size_t)(end + 4 - c->rx);
    return true;
}

static const char *reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 413: return "Payload Too Large";
    case 503: return "Service Unavailable";
    default: return "Error";
    }
}

// a complete request: the handler (outside the lwIP lock: it may use the SD card), then the answer is queued
static void serve(conn_t *c) {
    static web_req_t req;
    web_resp_t resp = {404, "text/plain; charset=utf-8", "not found\n", 10};
    if (c->overflow) resp = (web_resp_t){413, "text/plain; charset=utf-8", "too large\n", 10};
    else if (!parse(c, &req)) resp = (web_resp_t){400, "text/plain; charset=utf-8", "bad request\n", 12};
    else if (handler_) handler_(&req, &resp, resp_buf, sizeof(resp_buf));
    static char disp[128];
    disp[0] = 0;
    if (resp.filename) snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"%s\"\r\n", resp.filename);
    int n = snprintf(c->hdr, sizeof(c->hdr),
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n%s%sCache-Control: %s\r\n"
                     "Connection: close\r\n\r\n",
                     resp.status, reason(resp.status), resp.type, (unsigned)resp.len,
                     resp.gzip ? "Content-Encoding: gzip\r\n" : "", disp, resp.cache ? "max-age=300" : "no-store");
    bool streaming = false;
    cyw43_arch_lwip_begin();
    if (c->pcb && c->st == C_READY) {
        c->hdr_len = (uint16_t)n;
        c->body = resp.read ? NULL : resp.body;
        if (resp.read) {
            s_conn = (int)(c - conns);
            s_gen = c->gen;
            s_read = 0;
            s_readfn = resp.read;
            s_done = resp.done;
            streaming = true;
        }
        c->body_len = (uint32_t)resp.len;
        c->total = c->hdr_len + c->body_len;
        c->written = c->acked = 0;
        c->st = C_SEND;
        c->t0 = now_ms();
        if ((const char *)resp.body >= resp_buf && (const char *)resp.body < resp_buf + sizeof(resp_buf)) {
            resp_owner = (int)(c - conns);
        }
    }
    cyw43_arch_lwip_end();
    if (resp.read && !streaming && resp.done) resp.done();      // the client went away meanwhile
}

// the stream: more of the body into the ring (main loop, outside the lwIP lock: the read may use the SD card),
// and its end when the connection is gone
static void stream_poll(void) {
    if (s_conn < 0) return;
    conn_t *c = &conns[s_conn];
    if (c->gen != s_gen || c->st != C_SEND) {
        s_conn = -1;
        if (s_done) s_done();
        return;
    }
    uint32_t acked = c->acked > c->hdr_len ? c->acked - c->hdr_len : 0;
    uint32_t room = WEB_STREAM_BUF - (s_read - acked);
    uint32_t n = c->body_len - s_read, wrap = WEB_STREAM_BUF - s_read % WEB_STREAM_BUF;
    if (n > room) n = room;
    if (n > wrap) n = wrap;
    if (n > 2048) n = 2048;                                     // a little at a time: the emulated disks share the card
    if (!n || (room < 1024 && n < c->body_len - s_read)) return;
    int r = s_readfn(s_buf + s_read % WEB_STREAM_BUF, n);
    if (r <= 0) {                                               // the file can not be read: the client sees it short
        cyw43_arch_lwip_begin();
        if (c->gen == s_gen && c->pcb) {
            tcp_abort(c->pcb);
            forget(c);
        }
        cyw43_arch_lwip_end();
        return;
    }
    s_read += (uint32_t)r;
}

static void send_more(conn_t *c) {
    bool wrote = false;
    while (c->written < c->total) {
        uint32_t room = tcp_sndbuf(c->pcb);
        if (room < 256 && room < c->total - c->written) break;
        if (tcp_sndqueuelen(c->pcb) >= TCP_SND_QUEUELEN - 2) break;
        const uint8_t *p;
        uint32_t n;
        if (c->written < c->hdr_len) {
            p = (const uint8_t *)c->hdr + c->written;
            n = c->hdr_len - c->written;
        } else if (c->body) {
            uint32_t off = c->written - c->hdr_len;
            p = c->body + off;
            n = c->body_len - off;
        } else {                                                // the stream: what is in the ring
            uint32_t off = c->written - c->hdr_len, wrap = WEB_STREAM_BUF - off % WEB_STREAM_BUF;
            if (c->gen != s_gen || off >= s_read) break;
            p = s_buf + off % WEB_STREAM_BUF;
            n = s_read - off;
            if (n > wrap) n = wrap;
        }
        if (n > room) n = room;
        if (n > 2 * TCP_MSS) n = 2 * TCP_MSS;
        u8_t flags = c->written + n < c->total ? TCP_WRITE_FLAG_MORE : 0;   // no copy: hdr and body stay
        if (tcp_write(c->pcb, p, (u16_t)n, flags) != ERR_OK) break;
        c->written += n;
        wrote = true;
    }
    if (wrote) tcp_output(c->pcb);
}

void web_poll(void) {
    if (!listener) return;
    stream_poll();
    uint32_t now = now_ms();
    for (int i = 0; i < WEB_CONNS; i++) {
        conn_t *c = &conns[i];
        cyw43_arch_lwip_begin();
        cstate_t st = c->st;
        // signed: the lwIP callbacks set t0 meanwhile, it may be later than now (2026-10-17: unsigned, that closed
        // a download in the middle, and maybe the 1 in 300 requests that got no answer)
        int32_t idle = (int32_t)(now - c->t0);
        if (st == C_READ && idle > 10000) {                     // a client that does not finish its request
            close_conn(c);
            st = C_FREE;
        } else if (st == C_SEND) {
            if (idle > 30000) {                                 // 30 s without progress
                close_conn(c);
            } else {
                send_more(c);
                if (c->written == c->total && c->acked >= c->total) close_conn(c);
            }
        }
        cyw43_arch_lwip_end();
        if (st == C_READY && resp_owner < 0) serve(c);
    }
}
