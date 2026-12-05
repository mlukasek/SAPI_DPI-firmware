// The web server (common/web.c) on the PC with a stand-in of lwIP: uploads (PUT) delivered the way lwIP gives them,
// one segment per callback, or several in one chain as after a lost first segment (the out-of-order queue gives
// the resent segment and the ones queued behind it together, up to TCP_WND). Until 2026-12-05 such a chain overflowed
// the request buffer and the upload got 413 "too large".
//   gcc -I tests/host/stub -I common -o web_test tests/host/web_test.c && web_test
//   cl /nologo /I tests\host\stub /I common tests\host\web_test.c && web_test
//      (MSVC: a "x64 Native Tools" prompt or vcvars64.bat first)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "web.c"

uint64_t fake_us = 1000000;

// ---- lwIP stand-in: up to 4 client connections and the listener ----
#define PCBS 4
static struct tcp_pcb listen_pcb = {99}, pcbs[PCBS];
static void *args[PCBS];
static uint32_t recved[PCBS], written[PCBS], acked[PCBS];
static char out[PCBS][4096];
static bool closed[PCBS];
static tcp_accept_fn accept_fn;

static int idx(struct tcp_pcb *pcb) { return pcb == &listen_pcb ? -1 : (int)(pcb - pcbs); }
struct tcp_pcb *tcp_new_ip_type(u8_t type) { (void)type; return &listen_pcb; }
err_t tcp_bind(struct tcp_pcb *pcb, const void *ip, u16_t port) { (void)pcb; (void)ip; (void)port; return ERR_OK; }
struct tcp_pcb *tcp_listen_with_backlog(struct tcp_pcb *pcb, u8_t backlog) { (void)backlog; return pcb; }
void tcp_accept(struct tcp_pcb *pcb, tcp_accept_fn fn) { (void)pcb; accept_fn = fn; }
void tcp_arg(struct tcp_pcb *pcb, void *arg) { if (idx(pcb) >= 0) args[idx(pcb)] = arg; }
void tcp_recv(struct tcp_pcb *pcb, tcp_recv_fn fn) { (void)pcb; (void)fn; }
void tcp_sent(struct tcp_pcb *pcb, tcp_sent_fn fn) { (void)pcb; (void)fn; }
void tcp_err(struct tcp_pcb *pcb, tcp_err_fn fn) { (void)pcb; (void)fn; }
void tcp_nagle_disable(struct tcp_pcb *pcb) { (void)pcb; }
void tcp_recved(struct tcp_pcb *pcb, u16_t len) { recved[idx(pcb)] += len; }
err_t tcp_output(struct tcp_pcb *pcb) { (void)pcb; return ERR_OK; }
u16_t tcp_sndbuf(struct tcp_pcb *pcb) { (void)pcb; return 8192; }
u16_t tcp_sndqueuelen(struct tcp_pcb *pcb) { (void)pcb; return 0; }
err_t tcp_close(struct tcp_pcb *pcb) { if (idx(pcb) >= 0) closed[idx(pcb)] = true; return ERR_OK; }
void tcp_abort(struct tcp_pcb *pcb) { if (idx(pcb) >= 0) closed[idx(pcb)] = true; }
u8_t pbuf_free(struct pbuf *p) { (void)p; return 1; }
err_t tcp_write(struct tcp_pcb *pcb, const void *data, u16_t len, u8_t flags) {
    (void)flags;
    int i = idx(pcb);
    uint32_t keep = written[i] < sizeof(out[i]) - 1 ? (uint32_t)sizeof(out[i]) - 1 - written[i] : 0;
    memcpy(out[i] + written[i], data, len < keep ? len : keep);
    written[i] += len;
    return ERR_OK;
}

// ---- the handler: an upload goes to got ----
static uint8_t *got;
static uint32_t got_n;
static int ends;
static bool end_ok;

static int put(const void *b, uint32_t n) {
    memcpy(got + got_n, b, n);
    got_n += n;
    return (int)n;
}
static void put_end(bool ok, web_resp_t *r, char *buf, size_t size) {
    (void)buf; (void)size;
    ends++;
    end_ok = ok;
    if (r) *r = (web_resp_t){200, "text/plain", "ok\n", 3};
}
static void handler(const web_req_t *q, web_resp_t *r, char *buf, size_t size) {
    (void)buf; (void)size;
    if (q->upload) {
        r->put = put;
        r->put_end = put_end;
        return;
    }
    *r = (web_resp_t){200, "text/plain", "hello\n", 6};
}

// ---- the client: segments of at most TCP_MSS, some delivered together as one chain ----
static struct pbuf pb[16];
static uint8_t seg[16][TCP_MSS];

static void connect_client(int i) {
    memset(out[i], 0, sizeof(out[i]));
    written[i] = acked[i] = recved[i] = 0;
    closed[i] = false;
    pcbs[i].id = i;
    accept_fn(NULL, &pcbs[i], ERR_OK);
}

// bytes [from, from + n) of the stream as one chain of segments (n at most 16 segments)
static void deliver(int i, const uint8_t *stream, uint32_t from, uint32_t n) {
    int k = 0;
    for (uint32_t o = 0; o < n; k++) {
        uint16_t l = (uint16_t)(n - o < TCP_MSS ? n - o : TCP_MSS);
        memcpy(seg[k], stream + from + o, l);
        pb[k] = (struct pbuf){NULL, seg[k], 0, l};
        if (k) pb[k - 1].next = &pb[k];
        o += l;
    }
    uint32_t tot = 0;
    for (int j = k - 1; j >= 0; j--) pb[j].tot_len = (u16_t)(tot += pb[j].len);
    on_recv(args[i], &pcbs[i], &pb[0], ERR_OK);
}

static void poll_all(void) {
    fake_us += 1000;
    web_poll();
    for (int i = 0; i < PCBS; i++) {                // the client acknowledges what was sent
        if (args[i] && written[i] > acked[i] && !closed[i]) {
            u16_t n = (u16_t)(written[i] - acked[i] > 0xFFFF ? 0xFFFF : written[i] - acked[i]);
            acked[i] += n;
            on_sent(args[i], &pcbs[i], n);
        }
    }
}

static int fails;
static void check(bool ok, const char *what) {
    printf("  %-58s %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok) fails++;
}

// an upload of len bytes: the first delivery is first_n bytes (headers included) as one chain, the rest segment by
// segment as the window (TCP_WND minus what was not given back by tcp_recved) allows
static void upload(const char *title, uint32_t len, uint32_t first_n, uint32_t split) {
    printf("%s\n", title);
    static uint8_t stream[600000];
    uint8_t *body = malloc(len);
    for (uint32_t k = 0; k < len; k++) body[k] = (uint8_t)(k * 7 + k / 251);
    int h = snprintf((char *)stream, 512, "PUT /api/v1/file?path=/X.BIN HTTP/1.1\r\nHost: dpi\r\nX-DPI: 1\r\n"
                     "Content-Length: %u\r\n\r\n", (unsigned)len);
    memcpy(stream + h, body, len);
    uint32_t total = (uint32_t)h + len, sent = 0;
    if (first_n > total) first_n = total;
    free(got);
    got = malloc(len + 1);
    got_n = 0;
    ends = 0;
    connect_client(0);
    if (split) {                                    // a part of the headers alone first
        deliver(0, stream, 0, split);
        sent = split;
    }
    if (first_n > sent) {
        deliver(0, stream, sent, first_n - sent);
        sent = first_n;
    }
    for (int guard = 0; (sent < total || !ends || written[0] == 0) && guard < 200000; guard++) {
        uint32_t window = TCP_WND - (sent - recved[0]);
        if (sent < total && window >= TCP_MSS) {
            uint32_t n = total - sent < TCP_MSS ? total - sent : TCP_MSS;
            deliver(0, stream, sent, n);
            sent += n;
        } else {
            poll_all();
        }
    }
    for (int k = 0; k < 50; k++) poll_all();
    check(!strncmp(out[0], "HTTP/1.0 200", 12), "the answer is 200");
    if (strncmp(out[0], "HTTP/1.0 200", 12)) printf("    it was: %.40s\n", strtok(out[0], "\r"));
    check(ends == 1 && end_ok, "put_end once, ok");
    check(got_n == len && !memcmp(got, body, len), "the body put is the body sent");
    check(recved[0] == total, "the TCP window given back fully (tcp_recved = all bytes)");
    check(!u_lost, "the upload ring never overflowed");
    free(body);
}

int main(void) {
    web_init(80, handler);
    // in order, one segment per callback
    upload("PUT 100000 B, one segment per callback", 100000, 0, 0);
    // the first segment was lost: it comes again with the 7 queued behind it, 8 x 1460 = TCP_WND in one chain
    upload("PUT 100000 B, the first 8 segments in one chain", 100000, TCP_WND, 0);
    // a part of the headers alone, then the rest of them with a body chain of 10 KB
    upload("PUT 300000 B, headers split, then a chain of 10 KB", 300000, 10000, 60);
    // a small file all in the first chain
    upload("PUT 3000 B, all of it in the first chain", 3000, 0xFFFF, 0);

    printf("headers longer than the request buffer\n");
    connect_client(1);
    static uint8_t big[6000];
    int h = snprintf((char *)big, sizeof(big), "GET /x HTTP/1.1\r\nX-Long: ");
    memset(big + h, 'a', 4000);
    memcpy(big + h + 4000, "\r\n\r\n", 4);
    deliver(1, big, 0, (uint32_t)h + 4004);
    for (int k = 0; k < 20; k++) poll_all();
    check(!strncmp(out[1], "HTTP/1.0 413", 12), "the answer is 413");

    printf("%s\n", fails ? "FAILED" : "all PASS");
    return fails != 0;
}
