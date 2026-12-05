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

// C_HEAD: the headers of a PUT are here, the handler has not seen them yet; C_BODY: its body goes to put;
// C_WAIT: the handler answers later (web_resp_t later)
typedef enum { C_FREE, C_READ, C_READY, C_HEAD, C_BODY, C_SEND, C_WAIT } cstate_t;

typedef struct {
    struct tcp_pcb *pcb;
    cstate_t st;
    bool busy;                          // a PUT while another upload runs: answered 503, its body dropped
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
static uint32_t s_id, s_crc, s_len;     // the last stream: its number (X-Stream), the CRC32 of what was read

// the upload: bytes [u_out, u_in) of the body wait in the ring; u_owed of them were not given back to the TCP
// window yet (tcp_recved), which happens once they are put
static uint8_t u_ring[WEB_UPLOAD_BUF];
static volatile uint32_t u_in, u_out, u_owed;
static int u_conn = -1;
static uint32_t u_gen, u_len, u_done;
static bool u_failed, u_lost;
static int (*u_put)(const void *buf, uint32_t n);
static void (*u_end)(bool ok, web_resp_t *resp, char *buf, size_t size);
static uint32_t u_crc;                  // CRC32 of the bytes put

// the answer that comes later (one at a time)
static int l_conn = -1;
static uint32_t l_gen;
static bool (*l_fn)(web_resp_t *resp, char *buf, size_t size);

// CRC32 (IEEE, as zip and the page) with a table of 16: 2 steps per byte, 64 B instead of 1 KB of RAM
uint32_t web_crc32(uint32_t crc, const void *buf, size_t n) {
    static const uint32_t t[16] = {
        0x00000000, 0x1DB71064, 0x3B6E20C8, 0x26D930AC, 0x76DC4190, 0x6B6B51F4, 0x4DB26158, 0x5005713C,
        0xEDB88320, 0xF00F9344, 0xD6D6A3E8, 0xCB61B38C, 0x9B64C2B0, 0x86D3D2D4, 0xA00AE278, 0xBDBDF21C};
    const uint8_t *p = buf;
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ t[crc & 15];
        crc = (crc >> 4) ^ t[crc & 15];
    }
    return ~crc;
}

bool web_stream_crc(uint32_t id, uint32_t *bytes, uint32_t *crc, bool *complete) {
    if (!id || id != s_id) return false;
    *bytes = s_read;
    *crc = s_crc;
    *complete = s_read == s_len;
    return true;
}

uint32_t web_upload_crc(void) {
    return u_crc;
}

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

// into the upload ring; the TCP window keeps it from overflowing, u_lost if it ever did
static void ring_put(const uint8_t *p, uint32_t n) {
    while (n) {
        uint32_t i = u_in % WEB_UPLOAD_BUF, k = WEB_UPLOAD_BUF - i;
        if (k > n) k = n;
        if (u_in - u_out + k > WEB_UPLOAD_BUF) {
            u_lost = true;
            return;
        }
        memcpy(u_ring + i, p, k);
        u_in += k;
        p += k;
        n -= k;
    }
}

// the headers of a PUT are complete: its body from now on goes to the upload ring (one upload at a time)
static void put_headers(conn_t *c, size_t head) {
    if (u_conn >= 0) {
        c->busy = true;
        c->st = C_READY;
        return;
    }
    u_conn = (int)(c - conns);
    u_gen = c->gen;
    u_in = u_out = u_owed = 0;
    u_lost = false;
    ring_put((const uint8_t *)c->rx + head, c->rx_n - head);    // what came with the headers (window given back)
    c->rx_n = (uint16_t)head;
    c->rx[head] = 0;
    c->st = C_HEAD;
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    conn_t *c = arg;
    (void)err;
    if (!p) {                           // the client closed
        if (c) close_conn(c);
        else tcp_close(pcb);
        return ERR_OK;
    }
    if (c && (c->st == C_HEAD || c->st == C_BODY) && c - conns == u_conn) {
        for (struct pbuf *q = p; q; q = q->next) ring_put(q->payload, q->len);
        u_owed += p->tot_len;           // the window opens again when put (upload_poll)
        c->t0 = now_ms();
        pbuf_free(p);
        return ERR_OK;
    }
    uint32_t owed = 0;                  // bytes of p that went to the upload ring: their window opens when put
    if (c && c->st == C_READ) {
        struct pbuf *q = p;
        uint16_t off = 0;               // where q stops fitting into rx (q NULL: all of p is in rx)
        for (; q; q = q->next) {
            uint16_t n = q->len;
            if (c->rx_n + n > WEB_REQ_MAX) {
                n = (uint16_t)(WEB_REQ_MAX - c->rx_n);
                c->overflow = true;
            }
            memcpy(c->rx + c->rx_n, q->payload, n);
            c->rx_n += n;
            if (c->overflow) {
                off = n;
                break;
            }
        }
        c->rx[c->rx_n] = 0;
        char *end = strstr(c->rx, "\r\n\r\n");
        if (end && !strncmp(c->rx, "PUT ", 4)) {
            // A PUT: the body after the headers goes to the upload ring, also what did not fit into rx. A lost first
            // segment comes again together with the ones queued behind it, one chain up to TCP_WND; until 2026-12-05
            // that overflowed rx and a big upload was sometimes answered 413 "too large".
            c->overflow = false;
            put_headers(c, (size_t)(end + 4 - c->rx));
            if (q && c->st == C_HEAD && c - conns == u_conn) {
                ring_put((const uint8_t *)q->payload + off, (uint32_t)(q->len - off));
                owed = (uint32_t)(q->len - off);
                for (struct pbuf *r = q->next; r; r = r->next) {
                    ring_put(r->payload, r->len);
                    owed += r->len;
                }
                u_owed += owed;
            }
        } else if (c->overflow || complete(c)) {
            c->st = C_READY;
        }
    }
    if (p->tot_len > owed) tcp_recved(pcb, (u16_t)(p->tot_len - owed));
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
    if (!c) {                           // all busy: the oldest one silent for 1 s gives way, not the new one (a
        uint32_t now = now_ms();        // browser may keep one open in reserve and opens another when it is closed)
        for (int i = 0; i < WEB_CONNS; i++) {
            conn_t *o = &conns[i];
            if (o->st != C_READ || o->rx_n || (int32_t)(now - o->t0) <= 1000) continue;
            if (!c || (int32_t)(o->t0 - c->t0) < 0) c = o;
        }
        if (c) close_conn(c);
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

bool web_uploading(void) {
    return u_conn >= 0;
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
        } else if (!strncasecmp(p, "Authorization:", 14) && !r->password[0]) {     // Bearer <password> (MCP)
            char *v = p + 14;
            while (*v == ' ') v++;
            if (!strncasecmp(v, "Bearer ", 7)) {
                v += 7;
                while (*v == ' ') v++;
                char *e = strstr(v, "\r\n");
                snprintf(r->password, sizeof(r->password), "%.*s", (int)(e - v), v);
            }
        } else if (!strncasecmp(p, "Content-Type:", 13)) {
            char *v = p + 13;
            while (*v == ' ') v++;
            r->json = !strncasecmp(v, "application/json", 16);
        } else if (!strncasecmp(p, "X-DPI:", 6)) {
            r->x_dpi = true;
        } else if (!strncasecmp(p, "Content-Length:", 15)) {
            r->content_length = strtoul(p + 15, NULL, 10);
            r->has_length = true;
        }
    }
    r->body = end + 4;
    r->body_len = c->rx_n - (size_t)(end + 4 - c->rx);
    return true;
}

static const char *reason(int status) {
    switch (status) {
    case 200: return "OK";
    case 202: return "Accepted";
    case 400: return "Bad Request";
    case 401: return "Unauthorized";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 405: return "Method Not Allowed";
    case 409: return "Conflict";
    case 411: return "Length Required";
    case 413: return "Payload Too Large";
    case 500: return "Internal Server Error";
    case 503: return "Service Unavailable";
    case 507: return "Insufficient Storage";
    default: return "Error";
    }
}

static void answer(conn_t *c, web_resp_t resp);

static void upload_free(void) {         // the ring is free again; what is still owed opens the window
    cyw43_arch_lwip_begin();
    conn_t *c = &conns[u_conn];
    if (c->gen == u_gen && c->pcb && u_owed) tcp_recved(c->pcb, (u16_t)(u_owed > 0xFFFF ? 0xFFFF : u_owed));
    u_owed = 0;
    u_conn = -1;
    cyw43_arch_lwip_end();
}

// a complete request (or the headers of a PUT): the handler (outside the lwIP lock: it may use the SD card), then
// the answer is queued, or the upload goes on
static void serve(conn_t *c) {
    static web_req_t req;
    bool up = c->st == C_HEAD;
    web_resp_t resp = {404, "text/plain; charset=utf-8", "not found\n", 10};
    if (c->busy) resp = (web_resp_t){503, "text/plain; charset=utf-8", "an upload is running\n", 21};
    else if (c->overflow) resp = (web_resp_t){413, "text/plain; charset=utf-8", "too large\n", 10};
    else if (!parse(c, &req)) resp = (web_resp_t){400, "text/plain; charset=utf-8", "bad request\n", 12};
    else if (handler_) {
        req.upload = up;
        handler_(&req, &resp, resp_buf, sizeof(resp_buf));
    }
    if (up && resp.put) {                                       // taken: the body goes to put (upload_poll)
        u_put = resp.put;
        u_end = resp.put_end;
        u_len = req.content_length;
        u_done = 0;
        u_crc = 0;
        u_failed = false;
        cyw43_arch_lwip_begin();
        if (c->pcb && c->gen == u_gen && c->st == C_HEAD) {
            c->st = C_BODY;
            c->t0 = now_ms();
        }
        cyw43_arch_lwip_end();
        return;
    }
    if (up) upload_free();                                      // refused: the answer now, the body is dropped
    if (resp.later) {
        if (l_conn >= 0) {
            resp.later(NULL, NULL, 0);                          // it has to forget what it started
            resp = (web_resp_t){503, "text/plain; charset=utf-8", "another answer is being waited for\n", 35};
        } else {
            cyw43_arch_lwip_begin();
            if (c->pcb && c->st == C_READY) {
                l_conn = (int)(c - conns);
                l_gen = c->gen;
                l_fn = resp.later;
                c->st = C_WAIT;
                c->t0 = now_ms();
            }
            cyw43_arch_lwip_end();
            if (l_conn < 0) resp.later(NULL, NULL, 0);          // the client went away meanwhile
            return;
        }
    }
    answer(c, resp);
}

// the answer that comes later: ready? (main loop, outside the lwIP lock); the client gone: the handler forgets it
static void later_poll(void) {
    if (l_conn < 0) return;
    conn_t *c = &conns[l_conn];
    if (c->gen != l_gen || c->st != C_WAIT) {
        l_conn = -1;
        l_fn(NULL, NULL, 0);
        return;
    }
    if (resp_owner >= 0) return;                                // the buffer is another answer's still
    web_resp_t resp = {500, "text/plain; charset=utf-8", "no answer\n", 10};
    if (!l_fn(&resp, resp_buf, sizeof(resp_buf))) return;
    l_conn = -1;
    answer(c, resp);
}

// the answer: headers and body (or stream) queued for send_more
static void answer(conn_t *c, web_resp_t resp) {
    static char disp[160];
    uint32_t id = resp.read ? s_id + 1 : 0;
    int d = 0;
    disp[0] = 0;
    if (resp.filename) d = snprintf(disp, sizeof(disp), "Content-Disposition: attachment; filename=\"%s\"\r\n", resp.filename);
    if (id) snprintf(disp + d, sizeof(disp) - (size_t)d, "X-Stream: %lu\r\n", (unsigned long)id);
    int n = snprintf(c->hdr, sizeof(c->hdr),
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\n%s%sCache-Control: %s\r\n"
                     "Connection: close\r\n\r\n",
                     resp.status, reason(resp.status), resp.type, (unsigned)resp.len,
                     resp.gzip ? "Content-Encoding: gzip\r\n" : "", disp, resp.cache ? "max-age=300" : "no-store");
    bool streaming = false;
    cyw43_arch_lwip_begin();
    if (c->pcb && (c->st == C_READY || c->st == C_HEAD || c->st == C_BODY || c->st == C_WAIT)) {
        c->hdr_len = (uint16_t)n;
        c->body = resp.read ? NULL : resp.body;
        if (resp.read) {
            s_conn = (int)(c - conns);
            s_gen = c->gen;
            s_read = 0;
            s_id = id;
            s_crc = 0;
            s_len = (uint32_t)resp.len;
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

// the upload: the next piece of the ring to put (main loop, outside the lwIP lock: put writes the SD card), the
// TCP window opened by as much, and at the end of the body the answer of put_end
static void upload_poll(void) {
    if (u_conn < 0) return;
    conn_t *c = &conns[u_conn];
    if (c->gen == u_gen && c->st == C_HEAD) return;             // serve() first
    if (c->gen != u_gen || c->st != C_BODY) {                   // the client went away
        if (u_end) u_end(false, NULL, NULL, 0);
        u_end = NULL;
        upload_free();
        return;
    }
    uint32_t avail = u_in - u_out;
    if (avail) {
        uint32_t i = u_out % WEB_UPLOAD_BUF, n = WEB_UPLOAD_BUF - i;
        if (n > avail) n = avail;
        if (n > 2048) n = 2048;                                 // a little at a time: the emulated disks share the card
        uint32_t want = u_done < u_len ? u_len - u_done : 0;    // more than Content-Length is dropped
        uint32_t k = n < want ? n : want;
        if (k && !u_failed) {
            u_crc = web_crc32(u_crc, u_ring + i, k);
            if (u_put(u_ring + i, k) < 0) u_failed = true;
        }
        u_out += n;
        u_done += k;
        cyw43_arch_lwip_begin();
        uint32_t g = n < u_owed ? n : u_owed;
        if (c->gen == u_gen && c->pcb && g) tcp_recved(c->pcb, (u16_t)g);
        u_owed -= g;
        cyw43_arch_lwip_end();
    }
    if (u_done >= u_len && resp_owner < 0) {                    // all of it: the answer
        web_resp_t resp = {500, "text/plain; charset=utf-8", "upload failed\n", 14};
        if (u_end) u_end(!u_failed && !u_lost, &resp, resp_buf, sizeof(resp_buf));
        u_end = NULL;
        upload_free();
        answer(c, resp);
    }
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
    s_crc = web_crc32(s_crc, s_buf + s_read % WEB_STREAM_BUF, (uint32_t)r);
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
    upload_poll();
    later_poll();
    uint32_t now = now_ms();
    for (int i = 0; i < WEB_CONNS; i++) {
        conn_t *c = &conns[i];
        cyw43_arch_lwip_begin();
        cstate_t st = c->st;
        // signed: the lwIP callbacks set t0 meanwhile, it may be later than now (2026-10-17: unsigned, that closed
        // a download in the middle, and maybe the 1 in 300 requests that got no answer)
        int32_t idle = (int32_t)(now - c->t0);
        // C_READ: the request is short (WEB_REQ_MAX), 5 s from the connection is enough even with a resend or two
        // over a bad Wi-Fi, and the slot is free again for the others (4 of them); the body of an upload (since its
        // last bytes) and the answer that comes later keep 30 s, as the sending (C_SEND) below
        if ((st == C_READ && idle > 5000) || ((st == C_BODY || st == C_WAIT) && idle > 30000)) {    // a client that
                                                                // stopped sending, an answer that did not come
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
        if ((st == C_READY || st == C_HEAD) && resp_owner < 0) serve(c);
    }
}
