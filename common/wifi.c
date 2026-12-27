// Wi-Fi of the Pico 2 W, see wifi.h

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/dhcp.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "ini.h"
#include "wifi.h"
#include "board.h"
#include "shell.h"
#include "config.h"
#include "lwip/apps/mdns.h"
#include "lwip/raw.h"
#include "lwip/icmp.h"
#include "lwip/inet_chksum.h"
#include "cards.h"
#include "dpi_bus.h"
#include "repo_fs.h"

#define RETRY_FAST_MS 2000              // within a round, and the first 3 rounds
#define RETRY_SLOW_MS 60000             // then a round once a minute, for as long as it takes
#define JOIN_MAX_MS   30000             // a join without an end, or joined without an address: leave and try again
#define WIFI_SLOTS    11                // [wifi] ssid, ssid0 ... ssid9
#define WIFI_NETS     (WIFI_SLOTS + 1)  // and the test network of 'wifi fake' in front

static volatile uint8_t state = WIFI_INIT;
static char ssid[64];                   // the network tried now, or connected
static int tries;                       // rounds of automatic retries after a failed connection

// More networks (Martin 2026-12-04: whoever moves often need not change the configuration; 2026-12-05: any of them,
// numbered or not): [wifi] ssid, password, then ssid0, password0 ... ssid9, password9 in /DPI/SECRET.INI, gaps allowed.
// A round tries them in this order and the DPI stays with the first that connects; a lost connection starts at the
// first again. Keys without case (SSID2 = ssid2).
static char nets[WIFI_NETS][33];        // the SSIDs (up to 32 characters), read again at the start of every round
static int8_t net_slot[WIFI_NETS];      // its key: 0 = ssid, 1-10 = ssid0-ssid9, -1 = the test network
static uint8_t n_nets, nets_off;        // how many; 1 when the test network of 'wifi fake' is in front of them
static uint8_t net;                     // the one tried now (0 = the first)
static uint8_t net_tries;               // its tries in this round: a refused or failed one gets a second
static const char *net_file;            // where the list came from: SECRET.INI, or the old /DPI.INI of step 12
static char fake_ssid[33], fake_pw[64]; // test 'wifi fake': a network in front of the list, until the restart

static bool retry;
static absolute_time_t retry_at;
static int last_link = -100;
static bool want;                       // connect by itself: the SD card had the SSID and password
static absolute_time_t gone_until;      // test 'wifi drop': until then the access point "is not there"

static void schedule(void) {            // within a round the next try soon; between rounds 3 times soon, then slowly
    retry_at = make_timeout_time_ms(net || net_tries || tries < 3 ? RETRY_FAST_MS : RETRY_SLOW_MS);
    retry = true;
}

static uint32_t join_ms, noip_ms;       // when the first connection began joining, and got its link

// Joined, but no address (2026-12-27, DPI-1 after a power-off): the access point held the association and group frames
// came, but nothing the DPI sent went on into the network, so DHCP never answered; the link stays "no IP address", no
// event comes and the DPI waited for ever (8 min, until 'wifi drop'). A new join helps. DHCP takes 2 s here; 30 s is
// four or five of its questions.
static uint32_t half_ms;                // since when the link is JOIN or NOIP
static bool half_left;                  // we left because of it: counts as a failed try of this network
static uint8_t half_n;                  // times in a row (the log gets the first three)
static uint32_t n_half;                 // since the start
static uint8_t test_nodhcp;             // test 'wifi watch nodhcp [n]': so many joins get no address
static bool test_held;                  // this join is one of them
static char host[24] = "dpi";          // DPI.INI [web] name
static char name_[28];                  // the name in use: host, or host-2, host-3 ... when host is taken
static char service[40];                // the instance name of the web page: "DPI-1L dpi" (DPI_BOARD_NAME)
static uint16_t http_port;
static bool mdns_on;
static s8_t http_slot = -1;
static uint8_t name_no = 1;
static volatile uint8_t conflict;       // lwIP found the name (1) or the service name (2) taken by another device

// lwIP context: only tell the main loop (mdns_poll)
static void mdns_result(struct netif *n, u8_t result, s8_t slot) {
    (void)n;
    if (result == MDNS_PROBING_CONFLICT) conflict |= slot == 0 ? 1 : 2;
}

// mDNS once the first link is up: the name name_.local and the web page as a service (_http._tcp). Then lwIP
// follows the link by itself (MDNS_RESP_USENETIF_EXTCALLBACK). 2026-10-16 it was started at wifi_init without
// LWIP_NUM_NETIF_CLIENT_DATA (lwipopts.h) and stopped the firmware.
static void mdns_start(void) {
    if (mdns_on) return;
    mdns_on = true;
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    snprintf(service, sizeof(service), DPI_BOARD_NAME " %s", name_);
    cyw43_arch_lwip_begin();
    mdns_resp_register_name_result_cb(mdns_result);
    mdns_resp_init();
    if (mdns_resp_add_netif(n, name_) == ERR_OK && http_port) {
        http_slot = mdns_resp_add_service(n, service, "_http", DNSSD_PROTO_TCP, http_port, NULL, NULL);
    }
    cyw43_arch_lwip_end();
}

// Another device has the name (a second DPI in the network with the same [web] name): lwIP stops and leaves
// the choice to us (a TODO in its mdns.c), so it would answer to no name at all. Take host-2, host-3 ... as
// printers do; DPI.INI stays as it is, the next start tries host again.
static void mdns_poll(void) {
    uint8_t c = conflict;
    if (!c || !mdns_on) return;
    conflict = 0;
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    if (c & 1) {
        if (name_no >= 99) return;
        char old[sizeof(name_)];
        snprintf(old, sizeof(old), "%s", name_);
        snprintf(name_, sizeof(name_), "%s-%u", host, (unsigned)++name_no);
        snprintf(service, sizeof(service), DPI_BOARD_NAME " %s", name_);
        config_log("mDNS: the name %s.local is taken in the network, now %s.local", old, name_);
        cyw43_arch_lwip_begin();
        netif_set_hostname(n, name_);       // DHCP: from the next lease
        mdns_resp_rename_netif(n, name_);
        if (http_slot >= 0) mdns_resp_rename_service(n, (u8_t)http_slot, service);
        cyw43_arch_lwip_end();
    } else if (http_slot >= 0) {            // only the service name: another device announces "DPI-1L <name>"
        snprintf(service, sizeof(service), DPI_BOARD_NAME " %s (%u)", name_, (unsigned)++name_no);
        cyw43_arch_lwip_begin();
        mdns_resp_rename_service(n, (u8_t)http_slot, service);
        cyw43_arch_lwip_end();
    }
}

void wifi_mdns_http(uint16_t port) {
    http_port = port;
}

bool wifi_init(void) {
    state = WIFI_STARTING;
    if (cyw43_arch_init() != 0) {
        state = WIFI_NOT_SUPPORTED;
        return false;
    }
    cyw43_arch_enable_sta_mode();       // station = client of an access point
    // The name in the network: the DHCP host name (a router that keeps a DNS of its clients then knows it,
    // http://dpi) and mDNS (http://dpi.local), see mdns_start().
    char v[24];
    if (config_get("web", "name", v, sizeof(v)) && v[0]) snprintf(host, sizeof(host), "%s", v);
    snprintf(name_, sizeof(name_), "%s", host);
    cyw43_arch_lwip_begin();
    netif_set_hostname(&cyw43_state.netif[CYW43_ITF_STA], name_);
    cyw43_arch_lwip_end();
    // Power saving off: with the default the chip sleeps between beacons. Ping from the PC (step 14a): default
    // 18-171 ms (average 71), PERFORMANCE_PM average 66, NONE_PM 1-22 ms (average 2). Games over NET need short
    // delays; the DPI is powered from the bus. Set again after joining (wifi_poll): joining restores the default.
    cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);
    state = WIFI_DISCONNECTED;
    return true;
}

// "ssid" 0, "ssid0" ... "ssid9" 1-10 (any case); another key -1
static int slot_of(const char *key, const char *base) {
    size_t n = strlen(base);
    if (strncasecmp(key, base, n)) return -1;
    if (!key[n]) return 0;
    if (key[n] >= '0' && key[n] <= '9' && !key[n + 1]) return 1 + (key[n] - '0');
    return -1;
}

static char found_ssid[WIFI_SLOTS][33];

static void ssid_cb(const char *key, const char *value, void *ctx) {
    (void)ctx;
    int k = slot_of(key, "ssid");
    if (k >= 0 && value[0] && !found_ssid[k][0]) snprintf(found_ssid[k], sizeof(found_ssid[k]), "%s", value);
}

// The list of networks for a new round: one pass over [wifi] (~4 ms); the passwords stay in the file
static void load_nets(void) {
    static const char *const files[] = {"0:/DPI/SECRET.INI", "0:/DPI.INI"};    // new place first, then step 12
    nets_off = fake_ssid[0] ? 1 : 0;
    if (nets_off) {
        snprintf(nets[0], sizeof(nets[0]), "%s", fake_ssid);
        net_slot[0] = -1;
    }
    n_nets = nets_off;
    for (size_t f = 0; f < sizeof(files) / sizeof(files[0]) && n_nets == nets_off; f++) {
        memset(found_ssid, 0, sizeof(found_ssid));
        if (!ini_each(files[f], "wifi", ssid_cb, NULL)) continue;
        for (int k = 0; k < WIFI_SLOTS; k++) {
            if (!found_ssid[k][0]) continue;
            snprintf(nets[n_nets], sizeof(nets[0]), "%s", found_ssid[k]);
            net_slot[n_nets++] = (int8_t)k;
        }
        net_file = files[f];
    }
}

typedef struct {
    int slot;
    char *out;
    size_t size;
    bool found;
} pw_ctx_t;

static void pw_cb(const char *key, const char *value, void *ctx) {
    pw_ctx_t *c = ctx;
    if (!c->found && slot_of(key, "password") == c->slot) {
        snprintf(c->out, c->size, "%s", value);
        c->found = true;
    }
}

// Joins the network 'net', or the next one when it has no password. false: none left in this round, or the chip
// refused.
static void next_net(int link);

static bool try_net(void) {
    static char pw[96];                 // static: the core 0 stack is small; wiped right after use
    bool found = false;
    for (; net < n_nets && !found; net_tries = 0, net++) {
        if (nets_off && net == 0) {
            snprintf(pw, sizeof(pw), "%s", fake_pw);
            found = true;
        } else {
            pw_ctx_t c = {.slot = net_slot[net], .out = pw, .size = sizeof(pw)};
            found = ini_each(net_file, "wifi", pw_cb, &c) && c.found;
        }
        if (found) break;
    }
    if (!found) {
        memset(pw, 0, sizeof(pw));
        net = net_tries = 0;
        return false;
    }
    snprintf(ssid, sizeof(ssid), "%s", nets[net]);
    want = true;
    const char *join = time_reached(gone_until) ? ssid : "DPI-test-no-such-AP";
    int err = cyw43_arch_wifi_connect_async(join, pw, CYW43_AUTH_WPA2_AES_PSK);
    memset(pw, 0, sizeof(pw));
    state = err ? WIFI_ERROR : WIFI_CONNECTING;
    if (err) next_net(CYW43_LINK_FAIL);     // the chip refused: as a failed try, the round goes on (code review)
    return err == 0;
}

// A new round from the first network: at the start, 'wifi connect', and the retries
static bool new_round(void) {
    net = net_tries = 0;
    load_nets();
    if (!n_nets) {
        ssid[0] = 0;
        return false;
    }
    return try_net();
}

bool wifi_auto(void) {
    if (state == WIFI_NOT_SUPPORTED) {
        return false;
    }
    return new_round();
}

// This network failed: refused or failed, once more (after a hard restart of the Pico the first try is always
// "wrong password": the access point still knows the old session, the second works); not found, the next one.
// After the last one the round is over (net 0 again).
static void next_net(int link) {
    if (link != CYW43_LINK_NONET && ++net_tries < 2) return;
    net_tries = 0;
    if (n_nets > 1 && tries <= 1 && net + 1 < n_nets) {     // the first rounds only: a log line a minute is too much
        config_log("Wi-Fi: %s: %s, trying %s", nets[net], link == CYW43_LINK_NONET ? "access point not found" :
                   link == CYW43_LINK_BADAUTH ? "refused" : "failed", nets[net + 1]);
    }
    if (++net >= n_nets) net = 0;
}

void wifi_fake(const char *name, const char *pw) {
    snprintf(fake_ssid, sizeof(fake_ssid), "%s", name ? name : "");
    snprintf(fake_pw, sizeof(fake_pw), "%s", pw && pw[0] ? pw : "no-such-password");
}

// ---- keeping the connection (2026-11-18) ----
// UniFi showed the DPI-1L associated all night (7 h 31 min), yet in the morning it could not be reached; on 16. 11.
// the old board answered unicast but got no broadcast or multicast at all (docs/mereni.md). ARP of the PC and mDNS
// then fail although the link says "up". Two checks while the link is up:
// - group frames: a network normally has broadcasts and multicasts (ARP, mDNS) every few seconds (Martin's: dozens
//   a minute). Only in a network that had them (QUIET_MIN_SEEN in one connection): none for QUIET_MS, and at least
//   10 times the usual gap between them there (a quiet network may well have none for 10 min), = the DPI no longer
//   gets them;
// - the gateway answers ping, one echo request a minute; PING_MISSES unanswered in a row = nothing gets through.
// Either one: leave the access point and connect again (new keys; the retries of wifi_poll); a few seconds without
// Wi-Fi when it was needless. Every new connection without a healthy check after it doubles the wait (up to 8x).
// Only the ping may restart the DPI: after RECONNECTS_MAX new connections, as 'dpi restart', and only while SAPI is
// not running; with SAPI running it keeps connecting again.
// The log gets one line when the connection goes, one when it is back, one an hour while it stays away.
#define PING_EVERY_MS   60000u
#define PING_MISSES     5
#define QUIET_MS        600000u         // 10 min without a group frame
#define QUIET_MIN_SEEN  20u
#define RECONNECTS_MAX  3
#define AWAY_LOG_MS     3600000u
#define PING_ID         0xD1A1u         // ICMP identifier of our echo requests

static netif_input_fn input_next;       // the input of the netif (ethernet_input); ours counts in front of it
static volatile uint32_t n_group;       // frames to a group address (broadcast, multicast) since the start
static volatile bool deaf;              // test 'wifi watch deaf': group frames are not counted

static err_t count_input(struct pbuf *p, struct netif *n) {    // lwIP context
    if (!deaf && p->len && (((const uint8_t *)p->payload)[0] & 1u)) n_group++;     // I/G bit of the destination MAC
    return input_next(p, n);
}

static uint32_t group_last, group_at_ms, group_seen;    // n_group at the last look, when it grew, in this connection
static bool group_net;                  // this network has group frames (QUIET_MIN_SEEN in one connection)
static uint32_t group_gap_ms;           // the usual gap between them there (last known)
static uint32_t quiet_ms = QUIET_MS;
static uint32_t up_ms;                  // when the link came up (0 = it is not)

static struct raw_pcb *ping_pcb;
static ip4_addr_t ping_to;              // 0 = the gateway; 'wifi watch <ip>' for a test
static uint32_t ping_every_ms = PING_EVERY_MS;
static uint16_t ping_seq;
static volatile uint16_t ping_got;      // sequence number of the last answer (lwIP context)
static volatile uint32_t ping_got_us;
static uint32_t ping_sent_us, ping_rtt_us, ping_ok_ms;
static bool ping_pending;
static absolute_time_t ping_next;
static uint8_t ping_misses;

static uint8_t reconnects;              // new connections in a row without a healthy check after them
static bool ping_ok_since, group_since; // healthy since the last new connection
static bool forcing;                    // the link goes down because we left
static bool restart_wanted;
static uint32_t n_lost, n_back, n_forced, n_answers, n_unanswered;
static uint32_t lost_ms, lost_last_ms, away_last_ms, away_log_ms;
static ip4_addr_t last_ip;

static const char *link_name(int link) {
    switch (link) {
    case CYW43_LINK_DOWN: return "down";
    case CYW43_LINK_JOIN: return "joining";
    case CYW43_LINK_NOIP: return "no IP address";
    case CYW43_LINK_UP: return "up";
    case CYW43_LINK_FAIL: return "failed";
    case CYW43_LINK_NONET: return "access point not found";
    case CYW43_LINK_BADAUTH: return "refused";
    default: return "?";
    }
}

static u8_t ping_recv(void *arg, struct raw_pcb *pcb, struct pbuf *p, const ip_addr_t *addr) {   // lwIP context
    (void)arg, (void)pcb, (void)addr;
    uint8_t vhl;
    struct icmp_echo_hdr e;
    if (pbuf_copy_partial(p, &vhl, 1, 0) != 1) return 0;           // a raw pcb gets the IP header too
    if (pbuf_copy_partial(p, &e, sizeof(e), (u16_t)((vhl & 0x0Fu) * 4u)) != sizeof(e)) return 0;
    if (e.type != ICMP_ER || e.id != PP_HTONS(PING_ID)) return 0;  // not ours: lwIP goes on with it
    ping_got = lwip_ntohs(e.seqno);
    ping_got_us = time_us_32();
    pbuf_free(p);
    return 1;
}

static void ping_send(const ip4_addr_t *to) {
    cyw43_arch_lwip_begin();
    if (!ping_pcb && (ping_pcb = raw_new(IP_PROTO_ICMP)) != NULL) raw_recv(ping_pcb, ping_recv, NULL);
    struct pbuf *p = ping_pcb ? pbuf_alloc(PBUF_IP, sizeof(struct icmp_echo_hdr) + 8, PBUF_RAM) : NULL;
    if (p) {
        struct icmp_echo_hdr *e = (struct icmp_echo_hdr *)p->payload;
        memset(e, 0, p->len);
        ICMPH_TYPE_SET(e, ICMP_ECHO);
        e->id = PP_HTONS(PING_ID);
        e->seqno = lwip_htons(++ping_seq);
        e->chksum = inet_chksum(e, p->len);
        ip_addr_t a;
        ip_addr_copy_from_ip4(a, *to);
        raw_sendto(ping_pcb, p, &a);
        pbuf_free(p);
        ping_sent_us = time_us_32();
        ping_pending = true;
    }
    cyw43_arch_lwip_end();
}

static void connect_again(const char *why, bool may_restart) {
    ping_misses = 0;
    ping_pending = false;
    ping_ok_since = group_since = false;
    if (may_restart && reconnects >= RECONNECTS_MAX && !dpi_bus_sapi_running()) {
        config_log("Wi-Fi: %s, also after %d new connections: restarting the DPI", why, reconnects);
        reconnects = 0;
        restart_wanted = true;
        return;
    }
    if (reconnects < 255) reconnects++;
    n_forced++;
    config_log("Wi-Fi: %s: connecting again", why);
    forcing = true;
    tries = 0;
    cyw43_arch_lwip_begin();
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    cyw43_arch_lwip_end();
}

static void watch_poll(int link, uint32_t ms) {
    struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
    if (n->input && n->input != count_input) {      // every connection adds the netif again (cyw43_cb_tcpip_init)
        cyw43_arch_lwip_begin();
        input_next = n->input;
        n->input = count_input;
        cyw43_arch_lwip_end();
    }
    uint32_t g = n_group;
    if (g != group_last) {
        group_seen += g - group_last;
        group_last = g;
        group_at_ms = ms;
        group_since = true;
        if (group_seen >= QUIET_MIN_SEEN && up_ms) {
            group_net = true;
            group_gap_ms = (ms - up_ms) / group_seen;
        }
    }
    if (ping_pending && ping_got == ping_seq) {
        ping_pending = false;
        ping_rtt_us = ping_got_us - ping_sent_us;
        ping_ok_ms = ms;
        ping_misses = 0;
        ping_ok_since = true;
        n_answers++;
    }
    if (ping_ok_since && group_since) reconnects = 0;
    if (link != CYW43_LINK_UP) {
        up_ms = 0;
        ping_pending = false;
        return;
    }
    if (!up_ms) {                       // a new connection
        up_ms = ms;
        group_at_ms = ms;
        group_seen = 0;
        ping_next = make_timeout_time_ms(10000);
    }
    uint8_t k = reconnects < 3 ? reconnects : 3;
    static char why[112];
    uint32_t quiet = group_gap_ms * 10u > quiet_ms ? group_gap_ms * 10u : quiet_ms;
    if (group_net && ms - group_at_ms >= quiet << k) {
        uint32_t q = ms - group_at_ms;
        snprintf(why, sizeof(why), "no broadcast or multicast for %lu %s (usually one in %lu s, %lu in this connection)",
                 (unsigned long)(q < 120000u ? q / 1000u : q / 60000u), q < 120000u ? "s" : "min",
                 (unsigned long)((group_gap_ms + 999u) / 1000u), (unsigned long)group_seen);
        connect_again(why, false);
        return;
    }
    if (!time_reached(ping_next)) return;
    ping_next = make_timeout_time_ms(ping_every_ms);
    const ip4_addr_t *to = ip4_addr_isany_val(ping_to) ? netif_ip4_gw(n) : &ping_to;
    if (ping_pending) {
        ping_pending = false;
        n_unanswered++;
        if (++ping_misses >= PING_MISSES << k) {
            snprintf(why, sizeof(why), "%s has not answered %u pings in a row", ip4addr_ntoa(to), ping_misses);
            connect_again(why, true);
            return;
        }
    }
    if (!ip4_addr_isany(to)) ping_send(to);
}

// the link went away or came back (wifi_poll), and once an hour while it stays away
static void link_events(int prev, int link, uint32_t ms) {
    if (prev == CYW43_LINK_UP && link != CYW43_LINK_UP) {
        n_lost++;
        lost_ms = ms ? ms : 1;
        lost_last_ms = lost_ms;
        away_log_ms = ms;
        if (!forcing) config_log("Wi-Fi: connection lost (%s)", link_name(link));
        forcing = false;
    } else if (link == CYW43_LINK_UP && lost_ms) {
        n_back++;
        away_last_ms = ms - lost_ms;
        lost_ms = 0;
        int32_t rssi = 0;
        cyw43_wifi_get_rssi(&cyw43_state, &rssi);
        config_log("Wi-Fi: connected again to %s after %lu s (%d tries), %ld dBm, %s", ssid,
                   (unsigned long)(away_last_ms / 1000u), tries + 1, (long)rssi,
                   ip4addr_ntoa(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA])));
    }
}

static void ip_check(void) {
    const ip4_addr_t *ip = netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]);
    if (ip4_addr_isany(ip) || ip4_addr_eq(ip, &last_ip)) return;
    if (!ip4_addr_isany_val(last_ip)) {
        char was[16];
        snprintf(was, sizeof(was), "%s", ip4addr_ntoa(&last_ip));
        config_log("Wi-Fi: new IP address %s (was %s)", ip4addr_ntoa(ip), was);
    }
    ip4_addr_copy(last_ip, *ip);
}

void wifi_watch(const char *what, uint32_t s) {
    ip4_addr_set_zero(&ping_to);
    ping_every_ms = PING_EVERY_MS;
    quiet_ms = QUIET_MS;
    deaf = false;
    if (what && !strcmp(what, "deaf")) {            // as if the group frames stopped coming
        deaf = true;
        quiet_ms = (s ? s : 60) * 1000u;
    } else if (what && !strcmp(what, "nodhcp")) {   // as if DHCP did not answer: a new join, its DHCP client stopped
        test_nodhcp = s ? (uint8_t)(s > 200 ? 200 : s) : 1;
        cyw43_arch_lwip_begin();
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        cyw43_arch_lwip_end();
    } else if (what && ip4addr_aton(what, &ping_to)) {
        ping_every_ms = (s ? s : 10) * 1000u;       // ping this address instead (one nobody has: no answers)
    }
    reconnects = 0;
    ping_misses = 0;
    ping_pending = false;
    ping_next = make_timeout_time_ms(1000);
}

bool wifi_take_restart(void) {
    bool r = restart_wanted;
    restart_wanted = false;
    return r;
}

void wifi_poll(void) {
    if (state == WIFI_NOT_SUPPORTED || state == WIFI_INIT || state == WIFI_STARTING) {
        return;
    }
    mdns_poll();                        // a name taken by another device: the next one
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);     // includes "got an IP address"
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (link != last_link) {
        uint32_t ms = now;
        if (link == CYW43_LINK_JOIN && !join_ms) join_ms = ms;              // the phases of the first connection
        if (link == CYW43_LINK_NOIP && !noip_ms) noip_ms = ms;
        link_events(last_link, link, ms);
        int prev = last_link;
        last_link = link;
        if (link == CYW43_LINK_JOIN || link == CYW43_LINK_NOIP) half_ms = ms;
        struct netif *sta = &cyw43_state.netif[CYW43_ITF_STA];
        if (link != CYW43_LINK_NOIP && link != CYW43_LINK_UP) {
            if (test_held) {                    // the test is over with the end of this join
                test_held = false;
                cyw43_arch_lwip_begin();
                dhcp_start(sta);
                cyw43_arch_lwip_end();
            }
        } else if (test_nodhcp && !test_held) { // UP too: a known address may be back before this poll sees NOIP
            test_nodhcp--;
            test_held = true;
            cyw43_arch_lwip_begin();
            dhcp_stop(sta);                     // and the address kept from before
            netif_set_addr(sta, IP4_ADDR_ANY4, IP4_ADDR_ANY4, IP4_ADDR_ANY4);
            cyw43_arch_lwip_end();
        }
        if (link == CYW43_LINK_UP) {
            half_n = 0;
            state = WIFI_CONNECTED;
            static bool told;                   // once: how long the start took, on which try (2026-10-17: 6.1 s,
            if (!told) {                        // joining 2.9 s with the scan and WPA2, DHCP 1.9 s, try 1)
                told = true;
                uint32_t ms = to_ms_since_boot(get_absolute_time());
                config_log("Wi-Fi: connected to %s%s %lu ms after the start (joining %lu ms, DHCP %lu ms), try %d", ssid,
                           n_nets > 1 ? (net ? " (not the first network)" : " (the first network)") : "", (unsigned long)ms,
                           (unsigned long)(noip_ms && join_ms ? noip_ms - join_ms : 0),
                           (unsigned long)(noip_ms ? ms - noip_ms : 0), tries + 1);
            }
            tries = 0;
            net_tries = 0;
            mdns_start();
            cyw43_wifi_pm(&cyw43_state, CYW43_NONE_PM);   // again: joining sets the default power saving
        } else if (link == CYW43_LINK_JOIN || link == CYW43_LINK_NOIP) {
            state = WIFI_CONNECTING;
        } else if (link < 0 || (link == CYW43_LINK_DOWN && want)) {
            // Failed, or the access point went away (router switched off or restarted): connect again by itself.
            // A failed network gets a second try or the next one (next_net); a lost connection starts at the first
            // network again. Rounds: 3 times 2 s apart, then once a minute.
            if (want) {
                if (link < 0) next_net(link);
                else if (half_left) next_net(CYW43_LINK_FAIL);  // no address there: a second try, then the next network
                else if (prev == CYW43_LINK_UP || prev == CYW43_LINK_NOIP) net = net_tries = 0;   // lost: the first
                else if (prev == CYW43_LINK_JOIN) next_net(CYW43_LINK_FAIL);   // a join ended without an answer
                // else DOWN after a failure, counted already: an access point that sends deauthentication with a
                // refused password makes the driver go DOWN after BADAUTH (cyw43_ctrl.c; code review 2026-12-04)
                half_left = false;
                schedule();
            }
            state = want && tries < 3 ? WIFI_CONNECTING : link < 0 ? WIFI_ERROR : WIFI_DISCONNECTED;
        } else {
            state = WIFI_DISCONNECTED;
        }
    } else if (link == CYW43_LINK_UP && state == WIFI_CONNECTING) {
        state = WIFI_CONNECTED;         // 'wifi connect' to the network it is on: the link stays up, no change comes
    }
    if (want && (link == CYW43_LINK_JOIN || link == CYW43_LINK_NOIP) && now - half_ms >= JOIN_MAX_MS) {
        half_ms = now;                  // should the leave bring no event: once more after as long
        half_left = true;
        n_half++;
        if (half_n < 255) half_n++;
        if (half_n <= 3) {
            config_log("Wi-Fi: %s: %s for %u s, leaving and joining again%s", ssid, link == CYW43_LINK_NOIP ?
                       "joined, but no address from DHCP" : "joining without an end", JOIN_MAX_MS / 1000u,
                       half_n == 3 ? " (no more lines until it is connected)" : "");
        }
        cyw43_arch_lwip_begin();
        cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
        cyw43_arch_lwip_end();
    }
    if (retry && time_reached(retry_at)) {
        // A try blocks core 0: SECRET.INI 3-5 ms, cyw43_arch_wifi_connect_async 14 ms, up to 41 ms after a failed
        // try (the driver waits for the chip's answers; measured 2026-10-15). Core 1 answers the Z80 as before;
        // only a Z80 waiting for core 0 (a RAM disk block, a repository command) waits that much longer, once a
        // minute while there is no network. The devio watchdog does not fire: its 50 ms count from the moment
        // core 0 sees the waiting cycle, and core 0 serves it in the same pass. With DRAM ([bus] dram, not yet)
        // such a long WAIT would matter, as other long WAITs do.
        retry = false;
        if (link != CYW43_LINK_UP && link != CYW43_LINK_JOIN && link != CYW43_LINK_NOIP) {
            bool ok;
            if (!net && !net_tries) {           // a new round: the list again (SECRET.INI may have changed)
                tries++;
                ok = new_round();
            } else {
                ok = try_net();
            }
            if (!ok) schedule();                // the SD card is with the PC, or the chip refused: later
        }
    }
    if (link == CYW43_LINK_UP) ip_check();
    if (lost_ms && now - away_log_ms >= AWAY_LOG_MS) {
        away_log_ms = now;
        config_log("Wi-Fi: still not connected after %lu min (%d tries, %s)", (unsigned long)((now - lost_ms) / 60000u),
                   tries, link_name(link));
    }
    watch_poll(link, now);
}

void wifi_drop(uint32_t s) {
    if (state == WIFI_NOT_SUPPORTED) return;
    gone_until = make_timeout_time_ms(s * 1000);
    tries = 0;
    cyw43_arch_lwip_begin();
    cyw43_wifi_leave(&cyw43_state, CYW43_ITF_STA);
    cyw43_arch_lwip_end();
}

uint8_t wifi_state(void) {
    return state;
}

// the repository's WIFISTATUS (93h) and INFO ask this (repo.c has a weak default for builds without Wi-Fi)
uint8_t repo_wifi_state(void) {
    return state;
}

const char *wifi_ssid(void) {
    return ssid;
}

const char *wifi_ip(void) {
    if (state == WIFI_NOT_SUPPORTED || cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) != CYW43_LINK_UP) {
        return "";
    }
    return ip4addr_ntoa(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]));
}

void wifi_print_status(void) {
    static const char *const names[] = {"starting", "starting", "connecting", "connected", "not connected", "error",
                                        "not supported"};
    const char *name = state <= WIFI_NOT_SUPPORTED ? names[state] : "?";
    bool up = state == WIFI_CONNECTED;
    sh_head("Wi-Fi", "%s%s%s", up ? sh_green() : (state >= WIFI_DISCONNECTED ? sh_red() : ""), name, sh_off());
    if (state == WIFI_NOT_SUPPORTED) return;
    sh_line("network", "%s", ssid[0] ? ssid : "none ([wifi] ssid in /DPI/SECRET.INI)");
    if (n_nets) {                       // the order of trying; the DPI stays with the first that connects
        static char list[480];
        size_t at = 0;
        for (unsigned i = 0; i < n_nets && at < sizeof(list); i++) {
            char key[8] = "test";
            if (net_slot[i] == 0) snprintf(key, sizeof(key), "ssid");
            else if (net_slot[i] > 0) snprintf(key, sizeof(key), "ssid%d", net_slot[i] - 1);
            at += (size_t)snprintf(list + at, sizeof(list) - at, "%s%s (%s)", i ? ", " : "", nets[i], key);
        }
        sh_line("networks", "%s", list);
    }
    int link = cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA);
    if (link == CYW43_LINK_UP) {
        struct netif *n = &cyw43_state.netif[CYW43_ITF_STA];
        sh_line("IP", "%s", ip4addr_ntoa(netif_ip4_addr(n)));
        if (strcmp(name_, host)) sh_line("name", "%s%s.local%s (%s.local is taken by another device)", sh_red(), name_, sh_off(), host);
        else sh_line("name", "%s.local", name_);
        char mask[16];                  // ip4addr_ntoa has one buffer
        snprintf(mask, sizeof(mask), "%s", ip4addr_ntoa(netif_ip4_netmask(n)));
        sh_line("mask", "%s, gateway %s", mask, ip4addr_ntoa(netif_ip4_gw(n)));
        int32_t rssi = 0;
        if (cyw43_wifi_get_rssi(&cyw43_state, &rssi) == 0) {
            sh_line("signal", "%ld dBm (%s)", (long)rssi, rssi >= -60 ? "good" : rssi >= -75 ? "fair" : "weak");
        }
    }
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (link == CYW43_LINK_NOIP) {
        sh_line("IP", "%snone yet%s: joined %lu s ago, DHCP has not answered (a new join after %u s)", sh_red(), sh_off(),
                (unsigned long)((now - half_ms) / 1000u), JOIN_MAX_MS / 1000u);
    }
    if (link == CYW43_LINK_UP) {
        const ip4_addr_t *to = ip4_addr_isany_val(ping_to) ? netif_ip4_gw(&cyw43_state.netif[CYW43_ITF_STA]) : &ping_to;
        if (ping_misses) sh_line("ping", "%s%s: %u unanswered in a row%s", sh_red(), ip4addr_ntoa(to), ping_misses, sh_off());
        else if (ping_ok_ms) sh_line("ping", "%s answers, %lu ms, %lu s ago", ip4addr_ntoa(to),
                                     (unsigned long)((ping_rtt_us + 500u) / 1000u), (unsigned long)((now - ping_ok_ms) / 1000u));
        sh_line("group", "broadcast and multicast: %lu since the connection, the last %lu s ago", (unsigned long)group_seen,
                (unsigned long)((now - group_at_ms) / 1000u));
    }
    if (n_half) sh_line("no address", "%lu times left and joined again (no answer from DHCP)", (unsigned long)n_half);
    if (n_lost || n_forced) {
        sh_line("since start", "lost %lu times, back %lu; %lu new connections because of the checks", (unsigned long)n_lost,
                (unsigned long)n_back, (unsigned long)n_forced);
        if (lost_ms) sh_line("away", "%s%lu s now%s", sh_red(), (unsigned long)((now - lost_ms) / 1000u), sh_off());
        else sh_line("last lost", "%lu min ago, away %lu s", (unsigned long)((now - lost_last_ms) / 60000u),
                     (unsigned long)(away_last_ms / 1000u));
    }
    if (sh_detail()) sh_line("checks", "ping every %lu s (%lu answered, %lu not), quiet after %lu s (usual gap %lu ms)%s",
                             (unsigned long)(ping_every_ms / 1000u), (unsigned long)n_answers, (unsigned long)n_unanswered,
                             (unsigned long)((group_gap_ms * 10u > quiet_ms ? group_gap_ms * 10u : quiet_ms) / 1000u),
                             (unsigned long)group_gap_ms, deaf ? ", test: group frames not counted" : "");
    if (retry) sh_line("next try", "in %lld s", absolute_time_diff_us(get_absolute_time(), retry_at) / 1000000);
    if (!time_reached(gone_until)) sh_line("test", "the access point is gone ('wifi drop')");
    if (sh_detail()) sh_line("link", "%d (cyw43)", link);
}

// 'wifi scan' (2026-12-05): each network once. The chip reports every beacon and probe answer it hears, several of each
// access point, and a network of more access points (Martin: 3) once per each of them.
void wifi_scan(void) {
    static wifi_ap_t aps[24];
    printf("looking for networks (up to 10 s) ...\n");
    int n = wifi_scan_list(aps, (int)(sizeof(aps) / sizeof(aps[0])));
    if (n < 0) {
        printf("no Wi-Fi, or the scan did not start\n");
        return;
    }
    wifi_print_aps(aps, n, false);
}

// ---- wifi add, wifi forget (2026-12-05) ----

static wifi_ap_t *scan_out;
static int scan_max, scan_n, scan_hidden;
static uint8_t seen[64][6];             // the BSSIDs of this scan: each access point counted once
static int n_seen;

static int scan_collect(void *env, const cyw43_ev_scan_result_t *r) {
    (void)env;
    if (!r || !scan_out) return 0;
    bool known = false;
    for (int i = 0; i < n_seen && !known; i++) known = !memcmp(seen[i], r->bssid, 6);
    if (!known && n_seen < (int)(sizeof(seen) / sizeof(seen[0]))) memcpy(seen[n_seen++], r->bssid, 6);
    if (!r->ssid_len) {                                 // a hidden network: no name to offer
        if (!known) scan_hidden++;
        return 0;
    }
    char name[33];
    size_t n = r->ssid_len < 32 ? r->ssid_len : 32;
    memcpy(name, r->ssid, n);
    name[n] = 0;
    wifi_ap_t *a = NULL;
    for (int i = 0; i < scan_n && !a; i++) {
        if (!strcmp(scan_out[i].ssid, name)) a = &scan_out[i];
    }
    if (!a) {
        if (scan_n >= scan_max) return 0;
        a = &scan_out[scan_n++];
        memset(a, 0, sizeof(*a));
        memcpy(a->ssid, name, n + 1);
        a->rssi = r->rssi;
        a->channel = (uint8_t)r->channel;
        a->open = r->auth_mode == 0;
    } else if (r->rssi > a->rssi) {                     // the strongest access point of the network
        a->rssi = r->rssi;
        a->channel = (uint8_t)r->channel;
    }
    if (!known && a->aps < 255) a->aps++;
    if (r->channel < 16) a->chans |= (uint16_t)(1u << r->channel);
    return 0;
}

int wifi_scan_hidden(void) {
    return scan_hidden;
}

void wifi_print_aps(const wifi_ap_t *a, int n, bool numbered) {
    for (int i = 0; i < n; i++) {
        char ch[40] = "";
        size_t at = 0;
        for (int c = 1; c < 16 && at < sizeof(ch); c++) {
            if (a[i].chans & (1u << c)) at += (size_t)snprintf(ch + at, sizeof(ch) - at, "%s%d", at ? ", " : "", c);
        }
        char num[8] = "";
        if (numbered) snprintf(num, sizeof(num), "%2d  ", i + 1);
        printf("  %s%-32s  %4d dBm  %-8s  %u AP, ch %s\n", num, a[i].ssid, a[i].rssi,
               a[i].open ? "open" : "password", a[i].aps ? a[i].aps : 1, ch);
    }
    if (!n) printf("  no network in range\n");
    if (scan_hidden) printf("  and %d hidden access point%s (no name: 'wifi add <name>')\n", scan_hidden,
                            scan_hidden > 1 ? "s" : "");
}

int wifi_scan_list(wifi_ap_t *out, int max) {
    if (state == WIFI_NOT_SUPPORTED) return -1;
    scan_out = out;
    scan_max = max;
    scan_n = scan_hidden = n_seen = 0;
    cyw43_wifi_scan_options_t opts = {0};
    if (cyw43_wifi_scan(&cyw43_state, &opts, NULL, scan_collect) != 0) {
        scan_out = NULL;
        return -1;
    }
    absolute_time_t end = make_timeout_time_ms(10000);
    while (cyw43_wifi_scan_active(&cyw43_state) && !time_reached(end)) {
        dpi_serve_ms(50);                   // the emulated cards go on meanwhile
    }
    scan_out = NULL;
    for (int i = 1; i < scan_n; i++) {      // the strongest first
        for (int j = i; j > 0 && out[j].rssi > out[j - 1].rssi; j--) {
            wifi_ap_t t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    }
    return scan_n;
}

#define SECRET "0:/DPI/SECRET.INI"

static void slot_key(char *k, size_t size, const char *base, int slot) {     // 0 ssid, 1-10 ssid0-ssid9
    if (slot == 0) snprintf(k, size, "%s", base);
    else snprintf(k, size, "%s%d", base, slot - 1);
}

// a value for the INI in quotes, so that ';', '#' and blanks stay (ini_get takes the quotes off); NULL: it has both
static const char *quoted(const char *v, char *out, size_t size) {
    bool dq = strchr(v, '"') != NULL, sq = strchr(v, '\'') != NULL;
    if (dq && sq) return NULL;
    snprintf(out, size, dq ? "'%s'" : "\"%s\"", v);
    return out;
}

// The network into SECRET.INI: a network of that name gets the new password, a new one the key after the last used
// (it is tried last), the first free one when ssid9 is taken. The password is not logged.
const char *wifi_save(const char *name, const char *password, char *key, size_t ksize) {
    size_t pl = strlen(password);
    if (!name[0] || strlen(name) > 32) return "the name of a network has 1 to 32 characters";
    if (pl < 8 || pl > 64) return "a WPA2 password has 8 to 63 characters (or 64 hex digits)";
    memset(found_ssid, 0, sizeof(found_ssid));
    ini_each(SECRET, "wifi", ssid_cb, NULL);            // no file yet: all free
    int slot = -1, last = -1;
    for (int k = 0; k < WIFI_SLOTS; k++) {
        if (!found_ssid[k][0]) continue;
        last = k;
        if (!strcmp(found_ssid[k], name)) slot = k;
    }
    bool known = slot >= 0;
    if (!known) slot = last + 1;
    for (int k = 0; slot >= WIFI_SLOTS && k < WIFI_SLOTS; k++) {
        if (!found_ssid[k][0]) slot = k;
    }
    if (slot >= WIFI_SLOTS) return "all 11 places are taken (ssid, ssid0 ... ssid9): 'wifi forget' one first";
    static char v[100];
    char k1[12], k2[12];
    slot_key(k1, sizeof(k1), "ssid", slot);
    slot_key(k2, sizeof(k2), "password", slot);
    if (!quoted(name, v, sizeof(v))) return "the name has both kinds of quotes";
    if (!known && ini_set(SECRET, "wifi", k1, v) != FR_OK) return "/DPI/SECRET.INI can not be written";
    const char *q = quoted(password, v, sizeof(v));
    FRESULT fr = q ? ini_set(SECRET, "wifi", k2, v) : FR_OK;
    memset(v, 0, sizeof(v));
    if (!q) return "the password has both kinds of quotes";
    if (fr != FR_OK) return "/DPI/SECRET.INI can not be written";
    snprintf(key, ksize, "%s", k1);
    config_log("Wi-Fi: network '%s' %s as %s in /DPI/SECRET.INI (console)", name, known ? "has a new password" :
               "saved", k1);
    load_nets();
    return NULL;
}

// The network out of SECRET.INI: its name, or its key (ssid, ssid0 ... ssid9)
const char *wifi_forget(const char *name, char *key, size_t ksize) {
    memset(found_ssid, 0, sizeof(found_ssid));
    if (!ini_each(SECRET, "wifi", ssid_cb, NULL)) return "no /DPI/SECRET.INI";
    int slot = slot_of(name, "ssid");
    if (slot < 0 || !found_ssid[slot][0]) {
        slot = -1;
        for (int k = 0; k < WIFI_SLOTS && slot < 0; k++) {
            if (found_ssid[k][0] && !strcmp(found_ssid[k], name)) slot = k;
        }
    }
    if (slot < 0) return "no such network in /DPI/SECRET.INI ('wifi' lists them)";
    char k1[12], k2[12];
    slot_key(k1, sizeof(k1), "ssid", slot);
    slot_key(k2, sizeof(k2), "password", slot);
    if (ini_set(SECRET, "wifi", k1, "") != FR_OK || ini_set(SECRET, "wifi", k2, "") != FR_OK) {
        return "/DPI/SECRET.INI can not be written";
    }
    snprintf(key, ksize, "%s", k1);
    config_log("Wi-Fi: network '%s' (%s) removed from /DPI/SECRET.INI (console)", found_ssid[slot], k1);
    load_nets();
    return NULL;
}

int wifi_rssi(void) {
    int32_t rssi = 0;
    if (state != WIFI_CONNECTED || cyw43_wifi_get_rssi(&cyw43_state, &rssi) != 0) return 0;
    return (int)rssi;
}

const char *wifi_host(void) {
    return name_[0] ? name_ : host;
}

// Repository API WIFIINFO B1h (repo_fs.h): what DPI INFO of DPI.COM shows on SAPI
void repo_wifi_info(repo_res_t *res) {
    memset(res->data, 0, 32);
    res->data[0] = state;
    if (state == WIFI_CONNECTED && cyw43_tcpip_link_status(&cyw43_state, CYW43_ITF_STA) == CYW43_LINK_UP) {
        uint32_t a = ip4_addr_get_u32(netif_ip4_addr(&cyw43_state.netif[CYW43_ITF_STA]));   // a.b.c.d in memory
        memcpy(res->data + 1, &a, 4);
        res->data[5] = (uint8_t)(int8_t)wifi_rssi();
    }
    snprintf((char *)res->data + 6, 26, "%s", state == WIFI_NOT_SUPPORTED ? "" : wifi_host());
    res->out_len = 32;
}

