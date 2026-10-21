// A serial line over TCP, see tcpser.h. lwIP raw API; the callbacks run in the async context on core 0, the main
// loop takes the lwIP lock (cyw43_arch_lwip_begin) for its calls.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "tcpser.h"
#include "pool.h"

#define RING 1024
// TCP keepalive (2026-10-21): an idle client is asked after KEEP_IDLE_MS, then KEEP_CNT times KEEP_INTVL_MS apart;
// no answer: the connection is gone (on_err). A client whose end got lost in a bad Wi-Fi held a line for 16 min.
#define KEEP_IDLE_MS 20000u
#define KEEP_INTVL_MS 5000u
#define KEEP_CNT 4u

struct tcpser {
    struct tcp_pcb *listen, *client;
    bool telnet;
    uint8_t rx[RING], tx[RING];
    volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;
    int iac;                            // telnet: 0 normal, 1 after IAC, 2 option byte follows, 3 after CR
    char peer[16];                      // the client's IP address
    uint32_t since;
    uint32_t clients;                   // clients accepted so far (a new one may take the line at once)
};

static void put_rx(tcpser_t *t, uint8_t b) {
    if ((uint16_t)(t->rx_head - t->rx_tail) >= RING) return;     // full: lost (the window keeps this rare)
    t->rx[t->rx_head % RING] = b;
    __compiler_memory_barrier();
    t->rx_head++;
}

static void telnet_byte(tcpser_t *t, uint8_t b) {
    switch (t->iac) {
    case 1:                             // after IAC
        if (b == 255) { put_rx(t, 255); t->iac = 0; }
        else if (b >= 251 && b <= 254) t->iac = 2;    // WILL, WONT, DO, DONT + option
        else t->iac = 0;                // a command of its own (NOP, GA ...)
        return;
    case 2:
        t->iac = 0;
        return;
    case 3:                             // CR NUL = CR, CR LF = CR (the end of a line in telnet, RFC 854)
        t->iac = 0;
        if (b == 0 || b == '\n') return;
        break;
    }
    if (b == 255) { t->iac = 1; return; }
    put_rx(t, b);
    if (b == '\r') t->iac = 3;
}

static err_t on_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    tcpser_t *t = arg;
    (void)err;
    if (!p) {                           // the client left
        tcp_arg(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_err(pcb, NULL);
        tcp_close(pcb);
        if (t->client == pcb) t->client = NULL;
        return ERR_OK;
    }
    for (struct pbuf *q = p; q; q = q->next) {
        const uint8_t *d = q->payload;
        for (uint16_t i = 0; i < q->len; i++) {
            if (t->telnet) telnet_byte(t, d[i]); else put_rx(t, d[i]);
        }
    }
    tcp_recved(pcb, p->tot_len);
    pbuf_free(p);
    return ERR_OK;
}

static void on_err(void *arg, err_t err) {
    tcpser_t *t = arg;
    (void)err;
    if (t) t->client = NULL;            // the pcb is gone already
}

static err_t on_accept(void *arg, struct tcp_pcb *pcb, err_t err) {
    tcpser_t *t = arg;
    if (err != ERR_OK || !pcb) return ERR_VAL;
    if (t->client) {                    // one client at a time, as one cable: the new one takes the line, the old one goes
        struct tcp_pcb *old = t->client;    // (it may be dead: its end lost in the Wi-Fi, 2026-10-21)
        tcp_arg(old, NULL);
        tcp_recv(old, NULL);
        tcp_err(old, NULL);
        tcp_abort(old);
        t->client = NULL;
    }
    t->client = pcb;
    t->clients++;
    t->rx_head = t->rx_tail = 0;
    t->tx_tail = t->tx_head;            // what was sent to nobody is gone
    t->iac = 0;
    snprintf(t->peer, sizeof(t->peer), "%s", ipaddr_ntoa(&pcb->remote_ip));
    t->since = to_ms_since_boot(get_absolute_time());
    tcp_arg(pcb, t);
    tcp_recv(pcb, on_recv);
    tcp_err(pcb, on_err);
    tcp_nagle_disable(pcb);
    ip_set_option(pcb, SOF_KEEPALIVE);
    pcb->keep_idle = KEEP_IDLE_MS;
    pcb->keep_intvl = KEEP_INTVL_MS;
    pcb->keep_cnt = KEEP_CNT;
    if (t->telnet) {
        static const uint8_t hello[] = {255, 251, 1, 255, 251, 3};   // IAC WILL ECHO, IAC WILL SGA
        tcp_write(pcb, hello, sizeof(hello), TCP_WRITE_FLAG_COPY);
        tcp_output(pcb);
    }
    return ERR_OK;
}

// Once per line at the start, from the RAM pool (pool.h; until 2026-10-19 calloc, the heap): a line that cannot
// listen keeps its 2.1 KB, the DPI has few of them.
tcpser_t *tcpser_open(uint16_t port, bool telnet) {
    tcpser_t *t = pool_take("TCP lines", sizeof(*t));
    if (!t) return NULL;
    t->telnet = telnet;
    cyw43_arch_lwip_begin();
    struct tcp_pcb *pcb = tcp_new_ip_type(IPADDR_TYPE_ANY);
    if (pcb && tcp_bind(pcb, IP_ANY_TYPE, port) == ERR_OK) t->listen = tcp_listen_with_backlog(pcb, 1);
    else if (pcb) tcp_close(pcb);
    if (t->listen) {
        tcp_arg(t->listen, t);
        tcp_accept(t->listen, on_accept);
    }
    cyw43_arch_lwip_end();
    if (!t->listen) return NULL;
    return t;
}

int tcpser_read(tcpser_t *t) {
    if (t->rx_tail == t->rx_head) return -1;
    uint8_t b = t->rx[t->rx_tail % RING];
    __compiler_memory_barrier();
    t->rx_tail++;
    return b;
}

bool tcpser_write(tcpser_t *t, uint8_t b) {
    if (!t->client) return true;        // nobody listens: the character is gone, as on an open line
    if ((uint16_t)(t->tx_head - t->tx_tail) >= RING - 1) return false;
    if (t->telnet && b == 255) {        // IAC is sent twice
        t->tx[t->tx_head % RING] = 255;
        t->tx_head++;
    }
    t->tx[t->tx_head % RING] = b;
    t->tx_head++;
    return true;
}

bool tcpser_connected(tcpser_t *t) {
    return t->client != NULL;
}

void tcpser_poll(tcpser_t *t) {
    if (t->tx_tail == t->tx_head) return;
    cyw43_arch_lwip_begin();
    if (t->client) {
        bool wrote = false;
        while (t->tx_tail != t->tx_head) {
            uint16_t n = (uint16_t)(t->tx_head - t->tx_tail), at = t->tx_tail % RING;
            if (n > RING - at) n = RING - at;                 // up to the end of the ring
            uint16_t room = tcp_sndbuf(t->client);
            if (n > room) n = room;
            if (n == 0 || tcp_write(t->client, t->tx + at, n, TCP_WRITE_FLAG_COPY) != ERR_OK) break;
            t->tx_tail += n;
            wrote = true;
        }
        if (wrote) tcp_output(t->client);
    } else {
        t->tx_tail = t->tx_head;
    }
    cyw43_arch_lwip_end();
}

const char *tcpser_peer(tcpser_t *t) {
    return t && t->client ? t->peer : "";
}

uint32_t tcpser_since(tcpser_t *t) {
    return t ? t->since : 0;
}

uint32_t tcpser_clients(tcpser_t *t) {
    return t ? t->clients : 0;
}
