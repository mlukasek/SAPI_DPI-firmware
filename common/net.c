// Repository API, network commands 80h-89h (step 14b): one TCP client connection and DNS, as the Unicard
// (docs/unicard.md 4), with its faults fixed:
//   - TCPSTATUS byte 1 (0 in the Unicard) tells the state: 0 idle, 1 connecting, 2 connected, 3 failed, 4 closed by
//     the other side. Byte 0 stays 0/1, so an old client sees no difference; a failed connect is visible now.
//   - received data is kept until the Z80 takes it (16 KB, flow control through the TCP window): nothing is lost.
//   - DNS gives up after 5 s (UNKNOWN_HOST), a connect after 10 s (failed); the Unicard waited for ever.
//   - TCPSEND longer than 252 bytes is an error (repo.c); if lwIP has no room, error 5 (BUSY): send again.
// Runs on core 0 (repo_service). lwIP calls are wrapped in cyw43_arch_lwip_begin/end: its callbacks run in the
// background (async context) on core 0.

#include <string.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "lwip/dns.h"
#include "repo.h"
#include "repo_fs.h"
#include "wifi.h"
#include "net.h"

enum { T_IDLE, T_CONNECTING, T_CONNECTED, T_FAILED, T_CLOSED };
enum { D_IDLE, D_RESOLVING, D_RESOLVED, D_UNKNOWN, D_BADARGS };

#define RX_SIZE 16384u                  // more than the TCP window (8 x 1460): the window does the flow control
#define DNS_TIMEOUT_US 5000000u
#define CONNECT_TIMEOUT_US 10000000u  // lwIP would keep sending SYN much longer to an address nobody answers

static struct tcp_pcb *pcb;
static volatile uint8_t tstate;
static uint32_t connect_started;
static uint8_t ip[4] = {0, 0, 0, 0};
static uint16_t port;
static uint8_t rx[RX_SIZE];
static volatile uint32_t rx_head, rx_tail;  // written by the lwIP callback / by repo_service

static volatile uint8_t dstate;
static uint8_t dns_ip[4];
static uint32_t dns_started;

static uint32_t rx_count(void) {
    return rx_head - rx_tail;
}

// ---- lwIP callbacks (background, core 0) ----

static err_t on_recv(void *arg, struct tcp_pcb *p_pcb, struct pbuf *p, err_t err) {
    (void)arg;
    (void)err;
    if (!p) {                           // the other side closed: what came is still readable
        tstate = T_CLOSED;
        tcp_arg(p_pcb, NULL);
        tcp_recv(p_pcb, NULL);
        tcp_err(p_pcb, NULL);
        tcp_close(p_pcb);
        pcb = NULL;
        return ERR_OK;
    }
    if (RX_SIZE - rx_count() < p->tot_len) {
        return ERR_MEM;                 // no room: lwIP keeps the data and offers it again later
    }
    for (struct pbuf *q = p; q; q = q->next) {
        const uint8_t *d = (const uint8_t *)q->payload;
        for (uint16_t i = 0; i < q->len; i++) {
            rx[rx_head % RX_SIZE] = d[i];
            rx_head++;
        }
    }
    pbuf_free(p);                       // tcp_recved() comes when the Z80 takes the bytes (TCPRECV)
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    (void)arg;
    (void)err;
    pcb = NULL;                         // lwIP has freed the pcb already
    tstate = (tstate == T_CONNECTED) ? T_CLOSED : T_FAILED;
}

static err_t on_connected(void *arg, struct tcp_pcb *p_pcb, err_t err) {
    (void)arg;
    (void)p_pcb;
    tstate = (err == ERR_OK) ? T_CONNECTED : T_FAILED;
    return ERR_OK;
}

static void on_dns(const char *name, const ip_addr_t *addr, void *arg) {
    (void)name;
    (void)arg;
    if (dstate != D_RESOLVING) return;  // an old request, timed out meanwhile
    if (addr) {
        uint32_t a = ip4_addr_get_u32(ip_2_ip4(addr));
        memcpy(dns_ip, &a, 4);          // network order: first octet first
        dstate = D_RESOLVED;
    } else {
        dstate = D_UNKNOWN;
    }
}

// ---- the commands ----

void net_set_default(const uint8_t a[4], uint16_t p) {
    memcpy(ip, a, 4);
    port = p;
}

static void tcp_drop(void) {
    if (pcb) {
        tcp_arg(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_err(pcb, NULL);
        if (tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
        pcb = NULL;
    }
}

static void tcp_open(repo_res_t *res) {
    tcp_drop();
    rx_head = rx_tail = 0;
    if (wifi_state() != WIFI_CONNECTED) {
        tstate = T_FAILED;              // no network: TCPSTATUS shows it at once
        return;
    }
    pcb = tcp_new_ip_type(IPADDR_TYPE_V4);
    if (!pcb) {
        tstate = T_FAILED;
        res->err_code = REPO_ERR_BUSY;
        return;
    }
    tcp_nagle_disable(pcb);             // small Z80 packets go out at once
    tcp_arg(pcb, NULL);
    tcp_recv(pcb, on_recv);
    tcp_err(pcb, on_err);
    ip_addr_t a;
    IP4_ADDR(ip_2_ip4(&a), ip[0], ip[1], ip[2], ip[3]);
    IP_SET_TYPE(&a, IPADDR_TYPE_V4);
    tstate = T_CONNECTING;
    connect_started = time_us_32();
    if (tcp_connect(pcb, &a, port, on_connected) != ERR_OK) {
        tcp_drop();
        tstate = T_FAILED;
    }
}

// RESET 00h: the TCP connection goes as well (as a NET room), DNS forgets its answer
void repo_net_reset(void) {
    cyw43_arch_lwip_begin();
    tcp_drop();
    tstate = T_IDLE;
    rx_head = rx_tail = 0;
    dstate = D_IDLE;
    memset(dns_ip, 0, sizeof(dns_ip));
    cyw43_arch_lwip_end();
}

void repo_net_execute(const repo_req_t *r, repo_res_t *res) {
    const uint8_t *p = r->param;
    cyw43_arch_lwip_begin();
    switch (r->cmd) {
    case 0x80: {                        // TCPSTATUS: 10 B
        if (tstate == T_CONNECTING && time_us_32() - connect_started > CONNECT_TIMEOUT_US) {
            if (pcb) {
                tcp_arg(pcb, NULL);
                tcp_err(pcb, NULL);
                tcp_abort(pcb);
                pcb = NULL;
            }
            tstate = T_FAILED;          // nobody answered within 10 s
        }
        uint32_t n = rx_count();
        res->data[0] = tstate == T_CONNECTED ? 1 : 0;
        res->data[1] = tstate;
        res->data[2] = (uint8_t)(n > 0xFFFF ? 0xFF : n);
        res->data[3] = (uint8_t)(n > 0xFFFF ? 0xFF : n >> 8);
        memcpy(res->data + 4, ip, 4);
        res->data[8] = (uint8_t)port;
        res->data[9] = (uint8_t)(port >> 8);
        res->out_len = 10;
        break;
    }
    case 0x81:                          // TCPIP: 4 B, first octet first
        memcpy(ip, p, 4);
        break;
    case 0x82:                          // TCPPORT: WORD
        port = (uint16_t)(p[0] | p[1] << 8);
        break;
    case 0x83:                          // TCPOPEN (finishes in the background, TCPSTATUS shows it)
        tcp_open(res);
        break;
    case 0x84:                          // TCPCLOSE
        tcp_drop();
        tstate = T_IDLE;
        break;
    case 0x85: {                        // TCPSEND: WORD length (bit 15 = push now), data
        uint16_t n = (uint16_t)((p[0] | p[1] << 8) & 0x7FFF);
        if (tstate != T_CONNECTED || !pcb) {
            break;                      // not connected: dropped, as the Unicard
        }
        if (tcp_sndbuf(pcb) < n || tcp_write(pcb, p + 2, n, TCP_WRITE_FLAG_COPY) != ERR_OK) {
            res->err_code = REPO_ERR_BUSY;          // no room in lwIP now: the Z80 sends again
            break;
        }
        tcp_output(pcb);                // Nagle is off, push at once in any case
        break;
    }
    case 0x86: {                        // TCPRECV: WORD max -> WORD n, n bytes (n <= 253)
        uint32_t max = (uint32_t)(p[0] | p[1] << 8), n = rx_count();
        if (n > max) n = max;
        if (n > 253) n = 253;
        res->data[0] = (uint8_t)n;
        res->data[1] = (uint8_t)(n >> 8);
        for (uint32_t i = 0; i < n; i++) {
            res->data[2 + i] = rx[rx_tail % RX_SIZE];
            rx_tail++;
        }
        if (n && pcb) tcp_recved(pcb, (u16_t)n);   // open the window by what the Z80 took
        res->out_len = (uint16_t)(2 + n);
        break;
    }
    case 0x88: {                        // DNSREQ: name
        ip_addr_t a;
        if (!p[0]) {
            dstate = D_BADARGS;
            break;
        }
        dstate = D_RESOLVING;
        dns_started = time_us_32();
        memset(dns_ip, 0, sizeof(dns_ip));      // a failed request must not show the IP of an older one
        err_t e = dns_gethostbyname((const char *)p, &a, on_dns, NULL);
        if (e == ERR_OK) {              // a number or already in the cache
            uint32_t v = ip4_addr_get_u32(ip_2_ip4(&a));
            memcpy(dns_ip, &v, 4);
            dstate = D_RESOLVED;
        } else if (e != ERR_INPROGRESS) {
            dstate = D_BADARGS;
        }
        break;
    }
    case 0x89:                          // DNSRES: state, IP (4 B)
        if (dstate == D_RESOLVING && time_us_32() - dns_started > DNS_TIMEOUT_US) {
            dstate = D_UNKNOWN;         // no answer: give up (the Unicard waited for ever)
        }
        res->data[0] = dstate;
        memcpy(res->data + 1, dns_ip, 4);
        res->out_len = 5;
        break;
    default:
        res->err_code = REPO_ERR_NOT_IMPLEMENTED;
    }
    cyw43_arch_lwip_end();
}
