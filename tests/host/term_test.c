// The DPI's own terminal (common/serline.c tap, firmware/term.c) on the PC, with stand-ins for USB, TCP, the
// console and the pool:
//   cl /nologo /I tests\host\stub /I common /I firmware tests\host\term_test.c common\serline.c firmware\term.c
//      common\koi8.c && term_test
// (MSVC: a "x64 Native Tools" prompt or vcvars64.bat first)

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "serline.h"
#include "term.h"
#include "pool.h"

uint64_t fake_us = 1000000;
uint8_t *pool_mem;
int pool_pages;
static int lent;

void *pool_lend(const char *who, uint32_t size) { (void)who; lent++; return malloc(size); }
void pool_return(void *p) { lent--; free(p); }
bool usb_pc(void) { return false; }
bool usb_serial_claim(const char *who) { (void)who; return true; }
const char *usb_serial_owner(void) { return NULL; }
void usb_serial_describe(const char *what) { (void)what; }
void usb_serial_start(void) {}
int usb_serial_read(void) { return -1; }
bool usb_serial_write(uint8_t b) { (void)b; return true; }
bool usb_serial_connected(void) { return false; }
bool config_num(const char *v, uint32_t max, uint32_t *out) { *out = (uint32_t)strtoul(v, NULL, 10); return *out <= max; }
void config_problem(const char *fmt, ...) { (void)fmt; }
bool config_tcp_port(uint16_t port, const char *who) { (void)port, (void)who; return false; }
const char *sh_green(void) { return ""; }
const char *sh_off(void) { return ""; }
void sh_line(const char *label, const char *fmt, ...) { (void)label, (void)fmt; }
tcpser_t *tcpser_open(uint16_t port, bool telnet) { (void)port, (void)telnet; return NULL; }
int tcpser_read(tcpser_t *t) { (void)t; return -1; }
bool tcpser_write(tcpser_t *t, uint8_t b) { (void)t, (void)b; return true; }
bool tcpser_connected(tcpser_t *t) { (void)t; return false; }
void tcpser_poll(tcpser_t *t) { (void)t; }
const char *tcpser_peer(tcpser_t *t) { (void)t; return ""; }
uint32_t tcpser_since(tcpser_t *t) { (void)t; return 0; }

static int bad;

static void check(const char *what, bool ok) {
    if (!ok) {
        printf("BAD %s\n", what);
        bad++;
    }
}

static void sends(serline_t *l, const char *s) {
    while (*s) serline_write(l, (uint8_t)*s++);
}

int main(void) {
    static serline_t a, b;
    serline_open(&a, "card.dsm", "backend", "none", "DSM-1V line A, 10h");
    serline_open(&b, "card.dsm", "backend_b", "none", "DSM-1V line B, 14h");
    check("lines", serline_count() == 2 && serline_get(1) == &b && !serline_get(2));
    check("term_line default", term_line("") == &a);
    check("term_line number", term_line("2") == &b);
    check("term_line name", term_line("line b") == &b && term_line("14h") == &b && !term_line("DSP"));
    check("no DCD before", !serline_connected(&a));

    check("tap", !serline_tap(&a) && serline_tapped() == &a && lent == 1);
    check("DCD with the terminal", serline_connected(&a) && !serline_connected(&b));
    sends(&b, "not ours");
    check("other line not taken", serline_tap_count() == 0);

    // the card sends: CP/M, a Czech letter (KOI-8cs2 FAh), quotes, a backslash and BEL
    sends(&a, "\r\nA>DIR\r\n");
    serline_write(&a, 0xFA);
    sends(&a, "\"\\\x07");
    uint32_t from = 0;
    bool lost;
    char out[512];
    size_t n = term_json(&from, &lost, out, sizeof(out));
    printf("json: %s\n", out);
    check("json form", n > 2 && out[0] == '"' && out[n - 1] == '"' && !lost && from == serline_tap_count());
    check("json escapes", strstr(out, "\\u000d\\u000aA>DIR") && strstr(out, "\\\"\\\\\\u0007"));

    // plain: CR out, BS takes back, BEL out
    serline_tap(&b);                    // another line: an empty ring
    check("switch empties", serline_tap_count() == 0 && serline_tapped() == &b);
    sends(&b, "AB\bC\r\nX\x07Y\r\nA>");
    from = 0;
    term_plain(&from, &lost, out, sizeof(out));
    printf("plain: [%s]\n", out);
    check("plain", !strcmp(out, "AC\nXY\nA>"));
    check("prompt", term_at_prompt());
    sends(&b, "D");
    check("no prompt after a key", !term_at_prompt());

    // keys: ASCII and control keys as they are, Czech letters as KOI-8cs2, character by character
    check("keys DIR", term_type("DIR\r\x03", 5) == 5);
    int k[8], m = 0, c;
    while ((c = serline_read(&b)) >= 0 && m < 8) k[m++] = c;
    check("keys order", m == 5 && k[0] == 'D' && k[3] == '\r' && k[4] == 3);
    check("keys czech", term_type("\xc5\xbe\xc3\xa1" "ba", 6) == 4);    // zaba with marks: 4 characters
    m = 0;
    while ((c = serline_read(&b)) >= 0 && m < 8) k[m++] = c;
    printf("koi8: %02X %02X %02X %02X\n", k[0], k[1], k[2], k[3]);
    check("koi8 bytes", m == 4 && k[0] >= 0xC0 && k[1] >= 0xC0 && k[2] == 'b');
    char many[300];
    memset(many, 'x', sizeof(many));
    check("queue full", term_type(many, sizeof(many)) == 128 && serline_tap_room() == 0);
    while (serline_read(&b) >= 0) {}

    // the ring: more than a page, a late reader
    for (int i = 0; i < 5000; i++) serline_write(&b, (uint8_t)('0' + i % 10));
    from = 10;
    static char big[16384];
    n = term_json(&from, &lost, big, sizeof(big));
    check("lost", lost && n == 4096 + 2 && from == serline_tap_count());
    from = serline_tap_count() + 100;   // a count from before a restart
    n = term_json(&from, &lost, big, sizeof(big));
    check("future count", n == 2 && !lost);

    // DCD and the page back
    fake_us += 16000000;
    check("DCD gone", !serline_connected(&b));
    serline_tap_poll();
    check("page kept", lent == 1);
    fake_us += 50000000;
    serline_tap_poll();
    check("page back", lent == 0 && !serline_tapped() && !serline_connected(&b));
    sends(&b, "after");               // no terminal: nothing to keep, no crash

    printf(bad ? "%d BAD\n" : "all good\n", bad);
    return bad != 0;
}
