// The commands of the DPI console (common/shell): the table, the welcome and 'status', and the commands that
// work through the Repository API as a Z80 program would (repo ..., net get).
//
// Everyday commands (prompt DPI>): status, cards, ports, disk, tape, ramdisk, time, wifi, net, sd, config, sapi.
// Developer commands after 'expert' (DPI#): repo, bus, bm, usb, sd spi|reinit|test|probe|stress, wifi drop,
// net relay|get. The names before 2026-10-16 (pmd, rpd, zrd, sdcard, scan, auto, ngame, rtl, rdir, ...) still
// work, they are just not listed. tools/zrd.py uses echo, zrddump and zrdput: always allowed, never listed.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/watchdog.h"
#include "hardware/structs/busctrl.h"
#include "ff.h"
#include "f_util.h"
#include "dpi_bus.h"
#include "board.h"
#include "sniffer.h"
#include "bm.h"
#include "shell.h"
#include "devio.h"
#include "repo.h"
#include "repo_fs.h"
#include "koi8.h"
#include "wifi.h"
#include "ftpd.h"
#include "netgame.h"
#include "sdhealth.h"
#include "config.h"
#include "usb.h"
#include "cards.h"
#include "benchcheck.h"
#include "benchtest.h"
#include "dsm1.h"
#include "dsp1.h"
#include "ramdisk.h"
#include "systime.h"
#include "ntp.h"
#include "rtc72421.h"
#include "rpd1.h"
#include "zrd.h"
#include "zrdhw.h"
#include "rdhex.h"
#include "commands.h"
#include "stackmon.h"
#include "pool.h"
#include "vsys.h"
#include "warm.h"
#include "button.h"
#include "serline.h"
#include "telnet.h"
#include "printer.h"
#include "sapimem.h"
#include "memweb.h"
#include "debug.h"
#include "flashop.h"
#include "pico/bootrom.h"
#include "fwupdate.h"
#include "web.h"
#include "notice.h"
#include "boot/picoboot_constants.h"

// the main loop meanwhile, in its order (below; 2026-10-27: also the waits of NET, TCP and bus int0)
static void serve_for_ms(uint32_t ms);
#if defined(DPI_BOARD_DPI1)
#include "memwin.h"
#include "fdc.h"
#endif
#include "pico/stdio_usb.h"

#define LOG_SIZE 1024u                  // 'bus log': a few lines of text (static RAM is taken from the heap)

// ---- cycle hook (core 1): per-port statistics and the BFh log ----

static volatile uint32_t port_r[256], port_w[256];
static volatile uint8_t log_buf[LOG_SIZE];
static volatile uint32_t log_n;
static volatile uint8_t log_port = 0xBF;   // 'bus log port XX' (2026-10-17: the printer data on JPR port 03h)
static volatile bool log_reads;             // 'bus log port XX in': what was on the bus when the Z80 read it

void __not_in_flash_func(commands_cycle)(uint32_t pins) {
    zrd_track_pins(pins);               // the real RAM disk: what the Z80 left in its registers (bus master)
    uint8_t port = dpi_cycle_port(pins);
    if (dpi_cycle_is_read(pins)) {
        port_r[port]++;
        bm_uart_cycle(port, true, 0);   // a received character taken from a UART in the rack (bm.h)
        if (log_reads && port == log_port && log_n < LOG_SIZE) log_buf[log_n++] = dpi_cycle_data(pins);
    } else {
        port_w[port]++;
        bm_uart_cycle(port, false, dpi_cycle_data(pins));  // RTS on for a UART in the rack (bm.h)
        printer_cycle(port, dpi_cycle_data(pins));
        if (!log_reads && port == log_port && log_n < LOG_SIZE) {
            log_buf[log_n++] = dpi_cycle_data(pins);
        }
    }
}

// KOI-8cs2 bytes shown on the (UTF-8) console
static void print_koi(const uint8_t *b, size_t n) {
    static uint8_t tmp[256];               // static: the core 0 stack is small (2 KB)
    if (n > sizeof(tmp) - 1) n = sizeof(tmp) - 1;
    memcpy(tmp, b, n);
    tmp[n] = 0;
    static char utf8[512];
    koi8_to_utf8(tmp, utf8, sizeof(utf8));
    printf("%s", utf8);
}

static void print_bytes(const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) printf(" %02X", b[i]);
    printf("  |");
    print_koi(b, n);
    printf("|\n");
}

static void print_status(const uint8_t s[4]) {
    printf("status %02X %02X %02X %02X:", s[0], s[1], s[2], s[3]);
    if (s[0] & REPO_ST_PARAMRQ) printf(" PARAMRQ");
    if (s[0] & REPO_ST_DOUTRQ) printf(" DOUTRQ");
    if (s[0] & REPO_ST_DIR) printf(" DIR");
    if (s[0] & REPO_ST_IN_PROGRESS) printf(" IN_PROGRESS");
    if (s[0] & REPO_ST_ERROR) printf(" ERROR %u (FatFs %u)", s[2], s[3]);
    else if (s[0] & (REPO_ST_PARAMRQ | REPO_ST_DOUTRQ | REPO_ST_DIR)) printf(" count %u", s[2]);
    printf(", command %02X\n", s[1]);
}

static void read_status(uint8_t s[4]) {
    repo_out(0, 0x03);                  // STSR: status from the first byte
    for (int i = 0; i < 4; i++) s[i] = repo_in(0);
}

// "text" (UTF-8 from the console) -> KOI-8cs2 + 00 on the data port, as a SAPI program would send it
static void send_text(const char *text) {
    uint8_t koi[256];
    size_t n = utf8_to_koi8(text, koi, sizeof(koi));
    for (size_t i = 0; i < n; i++) repo_out(1, koi[i]);
    repo_out(1, 0x00);
}

// repo <cmd> [p ...]: hex bytes, or "text" (may contain spaces), sent as KOI-8cs2 + 00
static void cmd_repo(char *p) {
    while (p && *p == ' ') p++;
    if (!p || !*p) {
        sh_usage("repo");
        return;
    }
    repo_out(0, (uint8_t)strtoul(p, &p, 16));
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        if (*p == '"') {
            char *end = strchr(p + 1, '"');
            if (end) *end = 0;
            send_text(p + 1);
            p = end ? end + 1 : p + strlen(p);
        } else {
            repo_out(1, (uint8_t)strtoul(p, &p, 16));
        }
    }
    uint8_t s[4];
    read_status(s);
    uint32_t t0 = time_us_32();
    while ((s[0] & REPO_ST_IN_PROGRESS) && time_us_32() - t0 < 15000000u) {
        netgame_poll();                 // NET CREATE/JOIN: wait as a Z80 program would (the relay answers in the background)
        wifi_poll();
        serve_for_ms(10);               // up to 15 s: the emulated cards must not wait for it (the watchdog)
        read_status(s);
    }
    print_status(s);
    if ((s[0] & REPO_ST_DOUTRQ) && !(s[0] & REPO_ST_ERROR)) {
        static uint8_t out[256];
        uint32_t n = s[2];
        for (uint32_t i = 0; i < n; i++) out[i] = repo_in(1);
        printf("output %lu:", (unsigned long)n);
        print_bytes(out, n);
    }
}

// READDIR or FILELIST through the protocol, as a Z80 program would do it
static void cmd_dir(uint8_t cmd, const char *path) {
    repo_out(0, cmd);
    send_text(path ? path : "");
    uint8_t s[4];
    read_status(s);
    if (s[0] & REPO_ST_ERROR) {
        print_status(s);
        return;
    }
    uint32_t entries = 0;
    while (true) {
        read_status(s);
        if (!(s[0] & REPO_ST_DIR) || s[2] == 0) break;
        static uint8_t rec[256];
        uint32_t n = s[2];
        for (uint32_t i = 0; i < n; i++) rec[i] = repo_in(1);
        entries++;
        if (cmd == 0x41) {
            uint32_t size = rec[0] | rec[1] << 8 | rec[2] << 16 | (uint32_t)rec[3] << 24;
            unsigned d = rec[4] | rec[5] << 8, t = rec[6] | rec[7] << 8;
            printf("  %c %10lu  %04u-%02u-%02u %02u:%02u  %-13.13s %2u ", (rec[8] & 0x10) ? 'D' : '-',
                   (unsigned long)size, 1980 + (d >> 9), (d >> 5) & 15, d & 31, t >> 11, (t >> 5) & 63,
                   (const char *)rec + 9, rec[22]);
            print_koi(rec + 23, rec[22]);
            printf("\n");
        } else {
            printf("  ");
            for (uint32_t i = 0; i < n; i++) {
                if (rec[i] == 0x0D) rec[i] = (i + 1 < n) ? '\t' : 0;
            }
            print_koi(rec, n);
            printf("\n");
        }
    }
    printf("%lu entries\n", (unsigned long)entries);
}

// ---- files through the protocol (as a Z80 program would do it) ----

static bool status_ok(const char *what) {
    uint8_t s[4];
    read_status(s);
    if (s[0] & REPO_ST_ERROR) {
        printf("%s: ", what);
        print_status(s);
        return false;
    }
    return true;
}

static bool repo_open(const char *path, uint8_t mode) {
    repo_out(0, 0x50);
    repo_out(1, mode);
    send_text(path);
    return status_ok("OPEN");
}

static uint32_t repo_dword(uint8_t cmd) {           // TELL, SIZE
    repo_out(0, cmd);
    uint32_t v = 0;
    for (int i = 0; i < 4; i++) v |= (uint32_t)repo_in(1) << (8 * i);
    return v;
}

static void repo_seek(uint8_t mode, uint32_t n) {
    repo_out(0, 0x51);
    repo_out(1, mode);
    for (int i = 0; i < 4; i++) repo_out(1, (uint8_t)(n >> (8 * i)));
}

static void cmd_rget(const char *path) {
    if (!path || !repo_open(path, 0x01)) return;
    uint32_t size = repo_dword(0x56);
    uint32_t sum = 0;
    printf("size %lu: ", (unsigned long)size);
    for (uint32_t i = 0; i < size; i++) {
        uint8_t v = repo_in(1);
        sum += v;
        if (i < 200) putchar(v >= 0x20 || v == '\n' ? v : '.');
    }
    uint8_t s[4];
    read_status(s);
    printf("\nsum %08lX, ", (unsigned long)sum);
    print_status(s);
    repo_out(0, 0x54);
}

static void cmd_rput(const char *path, const char *text) {
    if (!path || !text || !repo_open(path, 0x0A)) return;     // write, create always
    for (const char *p = text; *p; p++) repo_out(1, (uint8_t)*p);
    repo_out(0, 0x54);
    if (status_ok("CLOSE")) printf("%u bytes written\n", (unsigned)strlen(text));
}

static uint8_t pattern(uint32_t i) {
    return (uint8_t)(i * 7u + (i >> 8) + (i >> 16));
}

// write kb KB through the protocol, read it back, SEEK/TELL/SIZE/TRUNC
static void cmd_rbig(const char *path, uint32_t kb) {
    uint32_t n = kb * 1024u;
    if (!path || !repo_open(path, 0x0B)) return;               // read, write, create always
    absolute_time_t t0 = get_absolute_time();
    for (uint32_t i = 0; i < n; i++) repo_out(1, pattern(i));
    int64_t us_w = absolute_time_diff_us(t0, get_absolute_time());
    if (!status_ok("write")) return;
    printf("written %lu B in %lld ms, TELL %lu, SIZE %lu\n", (unsigned long)n, (long long)(us_w / 1000),
           (unsigned long)repo_dword(0x55), (unsigned long)repo_dword(0x56));

    repo_seek(0, 0);
    t0 = get_absolute_time();
    uint32_t bad = 0;
    for (uint32_t i = 0; i < n; i++) {
        if (repo_in(1) != pattern(i)) bad++;
    }
    int64_t us_r = absolute_time_diff_us(t0, get_absolute_time());
    uint8_t s[4];
    read_status(s);
    printf("read back in %lld ms: %lu bad, EOF %s\n", (long long)(us_r / 1000), (unsigned long)bad,
           (s[0] & REPO_ST_EOF) ? "yes" : "NO");

    struct { uint8_t mode; uint32_t n; uint32_t want; } seeks[] = {
        {0, 5000, 5000}, {2, 100, 5101}, {3, 1, 5101}, {1, 10, n - 10}, {3, 0xFFFFFFu, 0},
    };
    for (size_t k = 0; k < sizeof(seeks) / sizeof(seeks[0]); k++) {
        repo_seek(seeks[k].mode, seeks[k].n);
        uint32_t tell = repo_dword(0x55);
        uint8_t v = repo_in(1);                 // reading moves on by one
        printf("SEEK %u,%lu: TELL %lu (want %lu), byte %02X (want %02X)%s\n", seeks[k].mode,
               (unsigned long)seeks[k].n, (unsigned long)tell, (unsigned long)seeks[k].want, v, pattern(tell),
               tell == seeks[k].want && v == pattern(tell) ? "" : "  <-- WRONG");
    }
    repo_seek(0, 3000);
    repo_out(0, 0x52);                          // TRUNC at 3000
    status_ok("TRUNC");
    printf("after TRUNC at 3000: SIZE %lu\n", (unsigned long)repo_dword(0x56));
    repo_seek(1, 0);                            // append at the end
    for (uint32_t i = 3000; i < 3100; i++) repo_out(1, pattern(i));
    repo_out(0, 0x54);
    status_ok("CLOSE");

    if (!repo_open(path, 0x01)) return;
    uint32_t size = repo_dword(0x56);
    bad = 0;
    for (uint32_t i = 0; i < size; i++) {
        if (repo_in(1) != pattern(i)) bad++;
    }
    printf("reopened: SIZE %lu (want 3100), %lu bad\n", (unsigned long)size, (unsigned long)bad);
    repo_out(0, 0x54);
    printf("rbig %s\n", size == 3100 && bad == 0 ? "PASSED" : "FAILED");
}

static FRESULT write_file(const char *path, const char *text) {
    FIL f;
    FRESULT fr = f_open(&f, path, FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK) return fr;
    UINT bw;
    fr = f_write(&f, text, (UINT)strlen(text), &bw);
    f_close(&f);
    return fr;
}

static void cmd_fixture(void) {
    static const char *const names[] = {
        "0:/DPITEST/readme.txt",
        "0:/DPITEST/žába.txt",                  // KOI-8cs2 has it
        "0:/DPITEST/Grüße aus Köln.txt",        // ü, ö yes; ß -> ss
        "0:/DPITEST/Łódź.txt",                  // Ł, ź -> L, z
        "0:/DPITEST/smích 😀.txt",              // emoji -> _
        "0:/DPITEST/Velmi dlouhé jméno souboru, které má víc než 31 znaků.txt",
    };
    f_mkdir("0:/DPITEST");
    f_mkdir("0:/DPITEST/podadresář");
    for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
        FRESULT fr = write_file(names[i], names[i]);
        printf("  %s: %s\n", names[i], FRESULT_str(fr));
    }
    // /DPI with DPI.INI and SECRET.INI: made by config_load at start
}

// ---- TCP and DNS through the protocol (as a Z80 program would do it) ----

static uint32_t repo_out_bytes(uint8_t cmd, uint8_t *out, uint32_t max) {   // command without parameters, output
    repo_out(0, cmd);
    uint8_t s[4];
    read_status(s);
    uint32_t n = (s[0] & REPO_ST_DOUTRQ) ? s[2] : 0;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t v = repo_in(1);
        if (i < max) out[i] = v;
    }
    return n;
}

// tget <host> [path]: DNSREQ/DNSRES, TCPIP, TCPPORT 80, TCPOPEN, TCPSTATUS until connected, TCPSEND a HTTP GET,
// TCPRECV until the other side closes; prints the beginning of the answer
static void cmd_tget(const char *host, const char *path) {
    static uint8_t b[260];
    if (!host) {
        sh_usage("net get");
        return;
    }
    absolute_time_t t0 = get_absolute_time();
    repo_out(0, 0x88);                              // DNSREQ
    send_text(host);
    do {
        repo_out_bytes(0x89, b, sizeof(b));         // DNSRES
        serve_for_ms(5);                            // up to 10 s: the emulated cards go on meanwhile
    } while (b[0] == 1 && absolute_time_diff_us(t0, get_absolute_time()) < 10000000);
    printf("DNS %s: state %u, %u.%u.%u.%u (%lld ms)\n", host, b[0], b[1], b[2], b[3], b[4],
           (long long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    if (b[0] != 2) return;
    repo_out(0, 0x81);                              // TCPIP
    for (int i = 1; i <= 4; i++) repo_out(1, b[i]);
    repo_out(0, 0x82);                              // TCPPORT 80
    repo_out(1, 80);
    repo_out(1, 0);
    repo_out(0, 0x83);                              // TCPOPEN
    t0 = get_absolute_time();
    do {
        repo_out_bytes(0x80, b, sizeof(b));         // TCPSTATUS
        serve_for_ms(5);
    } while (b[1] == 1 && absolute_time_diff_us(t0, get_absolute_time()) < 10000000);
    printf("TCPSTATUS %02X %02X (connected %u, state %u) after %lld ms\n", b[0], b[1], b[0], b[1],
           (long long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    if (b[0] != 1) return;
    char req[200];
    int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: " DPI_BOARD_NAME "\r\n\r\n",
                     path ? path : "/", host);
    repo_out(0, 0x85);                              // TCPSEND: length | 8000h (push), data
    repo_out(1, (uint8_t)n);
    repo_out(1, (uint8_t)(0x80 | (n >> 8)));
    for (int i = 0; i < n; i++) repo_out(1, (uint8_t)req[i]);
    uint8_t s[4];
    read_status(s);
    if (s[0] & REPO_ST_ERROR) {
        printf("TCPSEND: ");
        print_status(s);
        return;
    }
    uint32_t total = 0, shown = 0;
    absolute_time_t last = get_absolute_time();
    while (absolute_time_diff_us(last, get_absolute_time()) < 10000000) {
        repo_out(0, 0x86);                          // TCPRECV: max 253
        repo_out(1, 253);
        repo_out(1, 0);
        read_status(s);
        uint32_t n = (s[0] & REPO_ST_DOUTRQ) ? s[2] : 0;
        for (uint32_t i = 0; i < n; i++) b[i] = repo_in(1);
        uint32_t got = n >= 2 ? (uint32_t)(b[0] | b[1] << 8) : 0;
        for (uint32_t i = 0; i < got && shown < 400; i++, shown++) {
            uint8_t c = b[2 + i];
            putchar(c == '\n' || (c >= 0x20 && c < 0x7F) ? c : (c == '\r' ? 0 : '.'));
        }
        total += got;
        if (got) {
            last = get_absolute_time();
            continue;
        }
        repo_out_bytes(0x80, b, sizeof(b));         // TCPSTATUS: closed by the other side and nothing left?
        if (b[1] == 4 && (b[2] | b[3] << 8) == 0) break;
        serve_for_ms(5);                // up to 10 s: the emulated cards go on meanwhile
    }
    printf("\n... %lu bytes received in %lld ms\n", (unsigned long)total,
           (long long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    repo_out(0, 0x84);                              // TCPCLOSE
}

static void cmd_log(const char *a1, const char *a2, const char *a3) {
    if (a1 && strcmp(a1, "clear") == 0) {
        log_n = 0;
        printf("log cleared\n");
        return;
    }
    if (a1 && strcmp(a1, "port") == 0 && a2) {
        log_port = (uint8_t)strtoul(a2, NULL, 16);
        log_reads = a3 && strcmp(a3, "in") == 0;
        log_n = 0;
        printf("logging what the Z80 %s %02Xh (cleared)\n", log_reads ? "reads from" : "writes to", log_port);
        return;
    }
    uint32_t n = log_n;
    printf("%lu bytes %s %02Xh:\n", (unsigned long)n, log_reads ? "read from" : "written to", log_port);
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t k = n - i < 16 ? n - i : 16;
        uint8_t b[16];
        for (uint32_t j = 0; j < k; j++) b[j] = log_buf[i + j];
        printf("  %03lX:", (unsigned long)i);
        print_bytes(b, k);
    }
}

// a command that measures for a while: core 0 keeps serving the Z80 meanwhile, in the order of the main loop (without
// cards_poll a block of the emulated RAM disk not in the cache got FFh from the watchdog after 50 ms, 2026-10-26)
static void serve_for_ms(uint32_t ms) {
    absolute_time_t end = make_timeout_time_ms(ms);
    while (!time_reached(end)) {
        repo_service();
        cards_poll();
        if (board_ok()) printer_poll();     // its ring holds ~50 ms of printing
        if (devio_watchdog()) watchdog_log();   // as the main loop (the audit of 2026-10-27)
    }
}

void dpi_serve_ms(uint32_t ms) {
    serve_for_ms(ms);
}

static void cmd_stats(void) {
    memset((void *)port_r, 0, sizeof(port_r));
    memset((void *)port_w, 0, sizeof(port_w));
    serve_for_ms(1000);
    printf("port   reads/s  writes/s\n");
    for (int p = 0; p < 256; p++) {
        if (port_r[p] || port_w[p]) {
            printf("  %02X  %8lu  %8lu\n", p, (unsigned long)port_r[p], (unsigned long)port_w[p]);
        }
    }
}

// time [set YYYY-MM-DD HH:MM[:SS] | sync | rtc]
static void c_time(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    systime_print();
    ntp_print();
    rtc72421_print();
}

static void c_time_sync(int argc, char **argv, char *raw) {
    ntp_sync();
    printf("NTP: asking (the answer within about 5 s)\n");
    c_time(argc, argv, raw);
}

static void c_time_rtc(int argc, char **argv, char *raw) {
    rtc72421_follow_system();
    c_time(argc, argv, raw);
}

static void c_time_set(int argc, char **argv, char *raw) {
    int y, mo, d, h = 0, mi = 0, s = 0;
    if (argc < 1 || sscanf(argv[0], "%d-%d-%d", &y, &mo, &d) != 3 ||
        (argc > 1 && sscanf(argv[1], "%d:%d:%d", &h, &mi, &s) < 2) || y < 1980 || y > 2099 || mo < 1 || mo > 12 ||
        d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) {
        sh_usage("time set");
        return;
    }
    systime_set_local((uint32_t)systime_days_from_civil(y, mo, d) * 86400u + (uint32_t)(h * 3600 + mi * 60 + s), 0,
                      SYSTIME_CONSOLE);
    c_time(0, NULL, raw);
}

// ---- welcome and status ----

static bool sd_mounted;

bool commands_sd_mounted(void) {
    return sd_mounted;
}

// "DSM-1 10h, RPD-1 20h, ..."; indent > 0: wrapped before column 80, the next lines indented
static const char *card_list(int indent) {
    static char b[400];
    const char *name[24];
    uint8_t first[24];
    int n = devio_cards(name, first, 24);
    size_t o = 0;
    int w = indent;
    b[0] = 0;
    for (int i = 0; i < n && o + 48 < sizeof(b); i++) {
        char item[40];
        int l = snprintf(item, sizeof(item), "%s %02Xh", name[i], first[i]);
        if (i) {
            if (indent && w + 2 + l > 79) {
                o += (size_t)snprintf(b + o, sizeof(b) - o, ",\n%*s", indent, "");
                w = indent;
            } else {
                o += (size_t)snprintf(b + o, sizeof(b) - o, ", ");
                w += 2;
            }
        }
        o += (size_t)snprintf(b + o, sizeof(b) - o, "%s", item);
        w += l;
    }
    return n ? b : "none (DPI.INI)";
}

static const char *sd_short(void) {
    static char b[48];
    if (!sd_mounted) snprintf(b, sizeof(b), "%sno SD card%s", sh_red(), sh_off());
    else if (usb_disk_state() == USB_DISK_PC) snprintf(b, sizeof(b), "on the PC (USB disk)");
    else if (sd_health_trouble()) snprintf(b, sizeof(b), "%sNOT ANSWERING%s ('sd')", sh_red(), sh_off());
    else if (sd_health_errors()) snprintf(b, sizeof(b), "OK, %lu errors ('sd')", (unsigned long)sd_health_errors());
    else snprintf(b, sizeof(b), "%sOK%s", sh_green(), sh_off());
    return b;
}

static void gb(char *b, size_t n, uint64_t v) {    // 29.7 GB (GB = 2^30 B, as Windows counts), small ones in MB
    if (v >= (1ull << 30)) snprintf(b, n, "%lu.%lu GB", (unsigned long)(v >> 30), (unsigned long)((v % (1ull << 30)) * 10 >> 30));
    else snprintf(b, n, "%lu MB", (unsigned long)(v >> 20));
}

// "SAPI_SD", exFAT, 29.7 GB, 27.1 GB free ("" when not known)
static const char *volume(bool count_free) {
    static char b[96];
    sd_volume_t v;
    b[0] = 0;
    if (!sd_mounted || usb_disk_state() == USB_DISK_PC || sd_health_trouble() || !sd_volume(&v, count_free)) return b;
    char size[16], free[16] = "";
    gb(size, sizeof(size), v.size);
    if (v.free != UINT64_MAX) gb(free, sizeof(free), v.free);
    if (v.label[0]) snprintf(b, sizeof(b), "\"%s\", %s, %s", v.label, v.type, size);
    else snprintf(b, sizeof(b), "%s, %s", v.type, size);
    size_t o = strlen(b);
    if (free[0]) snprintf(b + o, sizeof(b) - o, ", %s free", free);
    return b;
}

static const char *wifi_short(void) {
    static char b[80];
    uint8_t st = wifi_state();
    if (wifi_ip()[0]) snprintf(b, sizeof(b), "%s%s%s, %s", sh_green(), wifi_ip(), sh_off(), wifi_ssid());
    else if (st == WIFI_NOT_SUPPORTED) snprintf(b, sizeof(b), "none");
    else if (!wifi_ssid()[0]) snprintf(b, sizeof(b), "off (no [wifi] ssid)");
    else if (st == WIFI_ERROR || st == WIFI_DISCONNECTED) snprintf(b, sizeof(b), "%snot connected%s ('%s')", sh_red(), sh_off(), wifi_ssid());
    else snprintf(b, sizeof(b), "connecting to '%s'", wifi_ssid());
    return b;
}

static const char *sapi_short(void) {
    static char b[48];
    if (!board_ok()) snprintf(b, sizeof(b), "%sunknown: wrong board, bus off%s", sh_red(), sh_off());
    else if (dpi_bus_sapi_running()) snprintf(b, sizeof(b), "%srunning%s", sh_green(), sh_off());
    else snprintf(b, sizeof(b), "%snot running%s (off, or held in reset)", sh_red(), sh_off());
    return b;
}

// what did not work as DPI.INI asks, or the wrong board (config_problem), red
static void print_problems(void) {
    int n = config_problems();
    if (!n) return;
    sh_head("Problems", "%s%d at the start: something did not work (DPI.INI, the board)%s", sh_red(), n, sh_off());
    for (int i = 0; i < n && i < CONFIG_PROBLEMS; i++) {
        char k[4];
        snprintf(k, sizeof(k), "%d", i + 1);
        sh_line(k, "%s%s%s", sh_red(), config_problem_text(i), sh_off());
    }
    if (n > CONFIG_PROBLEMS) sh_line("...", "%d more in 'config log'", n - CONFIG_PROBLEMS);
}

static void banner(void) {
    printf("\n%s" DPI_BOARD_NAME "%s firmware v" DPI_VERSION_TEXT "   SAPI %s", sh_bold(), sh_off(), sapi_short());
    printf("   SD card %s", sd_short());
    printf("\nWi-Fi %s", wifi_short());
    printf("\ncards %s\n", card_list(6));
    if (config_problems()) {
        printf("%s%d problem%s at the start: 'config'%s\n", sh_red(), config_problems(),
               config_problems() == 1 ? "" : "s", sh_off());
    }
    sh_hint("Type help or ? for the commands.");
}

#if defined(DPI_BOARD_DPI1)
// the RAM-1V emulated by the DPI (sapimem.h): one line for 'status' and 'cards'
static void ram1v_line(void) {
    int n, st = sapimem_ram1v_state(&n);
    switch (st) {
    case SAPIMEM_R1_WAIT: sh_line("RAM-1V", "emulated by the DPI, 64 KB (the card is checked 1 s after SAPI runs)"); break;
    case SAPIMEM_R1_OK: sh_line("RAM-1V", "emulated by the DPI, 64 KB; no card RAM-1V in the rack"); break;
    case SAPIMEM_R1_UNCHECKED: sh_line("RAM-1V", "%semulated by the DPI, 64 KB; the rack could not be checked for the card%s",
                                       sh_red(), sh_off()); break;
    case SAPIMEM_R1_STOPPED: sh_line("RAM-1V", "%semulation off: the card RAM-1V answered in the rack (%d of %d bytes); "
                                     "'bus ram1v on' when it is out%s", sh_red(), n, SAPIMEM_RAM_PROBES, sh_off()); break;
    default: break;
    }
}
#endif

static void c_status(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    uint32_t up = to_ms_since_boot(get_absolute_time()) / 1000;
    sh_head(DPI_BOARD_NAME, "firmware v" DPI_VERSION_TEXT ", up %lu h %02lu min %02lu s", (unsigned long)(up / 3600),
            (unsigned long)(up / 60 % 60), (unsigned long)(up % 60));
    sh_line("SAPI", "%s", sapi_short());
    uint32_t sec, us;
    systime_local(&sec, &us);
    int y, mo, d;
    systime_civil_from_days((int32_t)(sec / 86400), &y, &mo, &d);
    sh_line("time", "%04d-%02d-%02d %02lu:%02lu:%02lu (%s)", y, mo, d, (unsigned long)(sec / 3600 % 24),
            (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60), systime_source_name(systime_source()));
    sh_line("Wi-Fi", "%s", wifi_short());
    const char *vol = volume(false);
    sh_line("SD card", "%s%s%s", sd_short(), vol[0] ? ", " : "", vol);
    if (usb_serial_what()) sh_line("USB", "console, %s (second COM port)", usb_serial_what());
    else sh_line("USB", "console");
    sh_line("cards", "%s", card_list(sh_json() ? 0 : 2 + SH_LABEL + 1));
#if defined(DPI_BOARD_DPI1)
    ram1v_line();
#endif
    if (config_problems()) {
        sh_line("problems", "%s%d at the start ('config' shows them)%s", sh_red(), config_problems(), sh_off());
    }
    sh_hint("  details: cards, ports, lines, disk, tape, ramdisk, printer, wifi, sd, net, time, usb");
}

// ---- the commands of the table ----

#define UNUSED (void)argc, (void)argv, (void)raw

// a module command that takes its arguments as one string ("mount A image wp")
#define FORWARD(name, fn, sub)                                                      \
    static void name(int argc, char **argv, char *raw) {                            \
        (void)argc, (void)argv;                                                     \
        static char b[160];                                                         \
        snprintf(b, sizeof(b), "%s%s%s", sub, sub[0] && raw[0] ? " " : "", raw);    \
        fn(b[0] ? b : NULL);                                                        \
    }

static void c_cards(int argc, char **argv, char *raw) {
    UNUSED;
    cards_print();
#if defined(DPI_BOARD_DPI1)
    if (sapimem_ram1v_state(NULL) != SAPIMEM_R1_OFF) {
        sh_head("RAM-1V", "%s", sapimem_ram1v_state(NULL) == SAPIMEM_R1_STOPPED ? "the main memory of SAPI, not emulated now"
                : "0000h-FFFFh but the hole of the map, the main memory of SAPI ('bus win')");
        ram1v_line();
    }
#endif
    if (dpi_config.repo_enable) {
        sh_head("Repository", "%02Xh-%02Xh", dpi_config.repo_port, dpi_config.repo_port + 1);
        sh_line("for SAPI", "files on the SD card, time, Wi-Fi, TCP and DNS, NET (DPI.COM, games)");
    }
    if (cards_off()) {                  // one line: kept settings, not cards in the rack (2026-10-19)
        static char v[160];
        int n = 0;
        for (int i = 0; i < cards_off() && n < (int)sizeof(v) - 24; i++) {
            n += snprintf(v + n, sizeof(v) - (size_t)n, "%s%s %02Xh", i ? ", " : "", cards_off_name(i), cards_off_port(i));
        }
        sh_head("Off", "kept in DPI.INI with enable=0 ('card on <card>', 'card remove <card>')");
        sh_line("cards", "%s", v);
    }
    sh_hint("'bench' shows the physical cards in the rack%s", sh_detail() ? "" : ", 'expert' adds registers and counters");
}

// card on|off <card>: enable=1|0 in its section of DPI.INI, used at the next start
static void card_switch(bool on, char *raw) {
    while (*raw == ' ') raw++;
    if (!*raw) {
        printf("usage: card %s <card>   (DPP-1, IDE-1, DSM-1, zrd, rtc, RPD-1, RTC-1, DSP-1)\n", on ? "on" : "off");
        return;
    }
    const char *section = "";
    const char *why = cards_enable(raw, on, &section);
    if (why) printf("%s\n", why);
    else printf("[%s] enable=%d in DPI.INI: 'dpi restart' turns the card %s\n", section, on ? 1 : 0, on ? "on" : "off");
}
static void c_card_on(int argc, char **argv, char *raw) { (void)argc, (void)argv; card_switch(true, raw); }
static void c_card_off(int argc, char **argv, char *raw) { (void)argc, (void)argv; card_switch(false, raw); }
static void c_card_list(int argc, char **argv, char *raw) { UNUSED; cards_list_print(); }
static void c_card_add(int argc, char **argv, char *raw) {      // card add <type> [base]
    (void)raw;
    if (argc < 1 || argc > 2) {
        sh_usage("card add");
        return;
    }
    cards_add(argv[0], argc > 1 ? argv[1] : NULL);
}
static void c_card_remove(int argc, char **argv, char *raw) {   // card remove <card>
    (void)argc, (void)argv;
    while (*raw == ' ') raw++;
    if (!*raw) {
        sh_usage("card remove");
        return;
    }
    cards_remove(raw);
}

// bench: the physical cards in the rack (DPI.INI [bench]), applied by 'dpi restart'
static void c_bench(int argc, char **argv, char *raw) {
    UNUSED;
    cards_bench_print();
    benchtest_print();
}
// bench test [card|all]: the destructive test (benchtest.h); it asks first, the answers 'bench yes' / 'bench no'
static void c_bench_test(int argc, char **argv, char *raw) {
    (void)raw;
    const char *e = benchtest_start(argc ? argv[0] : NULL);
    if (e) printf("%s\n", e);
}
static void c_bench_yes(int argc, char **argv, char *raw) { UNUSED; benchtest_answer(true); }
static void c_bench_no(int argc, char **argv, char *raw) { UNUSED; benchtest_answer(false); }
static void c_bench_stop(int argc, char **argv, char *raw) { UNUSED; benchtest_stop(); }
static void c_bench_add(int argc, char **argv, char *raw) {     // bench add <name> [ports] [writes]
    (void)raw;
    bool writes = argc > 1 && sh_is(argv[argc - 1], "writes");
    int n = argc - (writes ? 1 : 0);
    if (n < 1 || n > 2 || (writes && n < 2)) {
        sh_usage("bench add");
        return;
    }
    const char *e = cards_bench_add(argv[0], n > 1 ? argv[1] : NULL, writes);
    if (e) {
        printf("%s\n", e);
        return;
    }
    cards_bench_print();
}
static void c_bench_check(int argc, char **argv, char *raw) {
    UNUSED;
    bench_check_run();
    bench_check_print();
}
static void c_bench_remove(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc != 1) {
        sh_usage("bench remove");
        return;
    }
    if (!cards_bench_remove(argv[0])) printf("no '%s' in [bench]\n", argv[0]);
    cards_bench_print();
}

// dpi: the DPI itself
static void c_dpi(int argc, char **argv, char *raw) {
    UNUSED;
    uint32_t up = to_ms_since_boot(get_absolute_time()) / 1000;
    sh_head(DPI_BOARD_NAME, "firmware v" DPI_VERSION_TEXT);
    sh_line("built", "%s %s", __DATE__, __TIME__);
    sh_line("board", "%s%s%s", board_ok() ? "" : sh_red(),
            board_ok() ? "check OK" : "WRONG BOARD: the bus is left alone (board.h)", board_ok() ? "" : sh_off());
    if (sh_detail()) sh_line("board pins", "%06lX (GP8-11, GP18-22 against the internal pulls)",
                             (unsigned long)board_check_pins());
    sh_line("up", "%lu h %02lu min %02lu s", (unsigned long)(up / 3600), (unsigned long)(up / 60 % 60),
            (unsigned long)(up % 60));
    sh_line("CPU", "RP2350, %lu MHz", (unsigned long)(clock_get_hz(clk_sys) / 1000000));
    uint32_t v = vsys_mv(), lo = vsys_min_mv(), hi = vsys_max_mv();
    if (v) {
        bool low = lo < 4400;
        sh_line("power", "VSYS %lu.%02lu V, %s%lu.%02lu%s-%lu.%02lu V since the start", (unsigned long)(v / 1000),
                (unsigned long)(v % 1000 / 10), low ? sh_red() : "", (unsigned long)(lo / 1000), (unsigned long)(lo % 1000 / 10),
                low ? sh_off() : "", (unsigned long)(hi / 1000), (unsigned long)(hi % 1000 / 10));
    }
    if (sh_detail()) {
        uint32_t s0 = stackmon_core0(), s1 = stackmon_core1();
        bool b0 = s0 > STACKMON_CORE0_SIZE - 512, b1 = s1 > STACKMON_CORE1_SIZE - 256;
        sh_line("stack", "at most: core 0 %s%lu%s of %u B, core 1 %s%lu%s of %u B", b0 ? sh_red() : "", (unsigned long)s0,
                b0 ? sh_off() : "", STACKMON_CORE0_SIZE, b1 ? sh_red() : "", (unsigned long)s1, b1 ? sh_off() : "",
                STACKMON_CORE1_SIZE);
    }
    bool bh = pool_heap_low();                  // the heap (FatFs) and the pool of the cards: 'mem' (pool.h)
    if (bh || sh_detail()) {
        sh_line("heap", "%s%lu B at most of %lu B%s%s, the RAM disk cache %d KB ('mem')", bh ? sh_red() : "",
                (unsigned long)pool_heap_peak(), (unsigned long)pool_heap_size(),
                pool_heap_refused() ? ", REFUSED" : "", bh ? sh_off() : "", pool_cache_pages() * (int)POOL_PAGE / 1024);
    }
}

// mem: the RAM (pool.h)
static void c_mem(int argc, char **argv, char *raw) {
    UNUSED;
    pool_print();
}

// dpi flash: the flash of the Pico; dpi flash test: erase and program a test area while SAPI runs (common/flashop.h,
// docs/plan.md point 18: is it safe for core 1 and how long does the Z80 stand)
#define FLASH_TEST_OFF 0x380000u        // 3.5 MB: in the future data partition, far above the firmware
static void flash_show(void) {
    uint32_t ops, hold, last, end = flashop_image_end();
    flashop_stats(&ops, &hold, &last);
    const flashop_layout_t *l = flashop_layout();
    static const char *const types[] = {"normal", "?", "BOOTSEL", "RAM image", "after an update"};
    sh_head("flash", "%u KB", (unsigned)(PICO_FLASH_SIZE_BYTES / 1024u));
    if (!l->count) {
        sh_line("partitions", "none: the firmware lies from the start of the flash");
    } else {
        static const char *const names[FLASHOP_PARTS] = {"A", "B", "data", "4"};
        for (int i = 0; i < l->count; i++) {
            char label[16];
            snprintf(label, sizeof(label), "partition %s", names[i]);
            sh_line(label, "%05lXh-%05lXh, %lu KB%s", (unsigned long)l->first[i], (unsigned long)(l->end[i] - 1u),
                    (unsigned long)((l->end[i] - l->first[i]) / 1024u), i == l->boot ? ", the firmware runs here" : "");
        }
    }
    sh_line("firmware", "%lu KB; the last start %s%s", (unsigned long)(end / 1024u),
            l->boot_type < 5 ? types[l->boot_type] : "other",
            l->tbyb & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING ? ", not bought yet" : "");
    sh_line("operations", "%lu since the start; the Z80 held at most %lu us, the last operation %lu us",
            (unsigned long)ops, (unsigned long)hold, (unsigned long)last);
#if defined(DPI_TEST_ALT)
    sh_line("test", "the alternative test image (DPI_TEST_ALT)");
#endif
}
static void c_dpi_flash(int argc, char **argv, char *raw) {
    UNUSED;
    flash_show();
}
// dpi flash crc: the CRC32 of the running firmware by the DMA sniffer (the quick check at the start) and by the CPU
static void c_dpi_flash_crc(int argc, char **argv, char *raw) {
    UNUSED;
    uint32_t len = flashop_image_end(), t0 = time_us_32();
    uint32_t dma = flashop_crc32((const void *)XIP_BASE, len), t1 = time_us_32();
    uint32_t cpu = web_crc32(0, (const void *)XIP_BASE, len), t2 = time_us_32();
    sh_head("flash crc", "%lu KB of the running firmware", (unsigned long)(len / 1024u));
    sh_line("DMA", "%08lX in %lu ms", (unsigned long)dma, (unsigned long)((t1 - t0) / 1000u));
    sh_line("CPU", "%08lX in %lu ms%s", (unsigned long)cpu, (unsigned long)((t2 - t1) / 1000u),
            dma == cpu ? ", the same" : ", DIFFERENT");
}
static uint8_t flash_pattern(uint32_t sector, uint32_t i) {
    return (uint8_t)(i * 7u + sector * 13u + (i >> 8));
}
static void c_dpi_flash_test(int argc, char **argv, char *raw) {
    (void)raw;
    uint32_t n = argc ? (uint32_t)strtoul(argv[0], NULL, 0) : 16u;
    if (argc > 1 || n < 1u || n > 64u) {
        sh_usage("dpi flash test");
        return;
    }
    uint8_t *b = malloc(FLASHOP_SECTOR);
    if (!b) {
        printf("no RAM for a sector\n");
        return;
    }
    const uint8_t *x = flashop_phys(FLASH_TEST_OFF);  // physical: with partitions XIP_BASE is the firmware
    uint32_t len = n * FLASHOP_SECTOR, bad = 0;
    const char *e = NULL;
    uint32_t t0 = time_us_32();
    flashop_erase(FLASH_TEST_OFF, len, &e);
    uint32_t t_erase = time_us_32() - t0;
    for (uint32_t i = 0; !e && i < len; i++) bad += x[i] != 0xFFu;
    uint32_t t1 = time_us_32();
    for (uint32_t s = 0; !e && s < n; s++) {
        for (uint32_t i = 0; i < FLASHOP_SECTOR; i++) b[i] = flash_pattern(s, i);
        flashop_program(FLASH_TEST_OFF + s * FLASHOP_SECTOR, b, FLASHOP_SECTOR, &e);
    }
    uint32_t t_prog = time_us_32() - t1;
    for (uint32_t s = 0; !e && s < n; s++) {
        for (uint32_t i = 0; i < FLASHOP_SECTOR; i++) bad += x[s * FLASHOP_SECTOR + i] != flash_pattern(s, i);
    }
    if (!e) flashop_erase(FLASH_TEST_OFF, len, &e);    // left erased
    free(b);
    sh_head("flash test", "%lu KB at %05lXh", (unsigned long)(len / 1024u), (unsigned long)FLASH_TEST_OFF);
    sh_line("erase", "%lu ms, %lu us a sector of 4 KB", (unsigned long)(t_erase / 1000u), (unsigned long)(t_erase / n));
    sh_line("program", "%lu ms, %lu us a sector", (unsigned long)(t_prog / 1000u), (unsigned long)(t_prog / n));
    sh_line("check", bad ? "%lu bytes wrong" : "all bytes right", (unsigned long)bad);
    if (e) sh_line("error", "%s", e);
    flash_show();
}
static absolute_time_t restart_at;
static bool restart_due;

static void c_dpi_restart(int argc, char **argv, char *raw) {
    UNUSED;
    if (usb_disk_state() == USB_DISK_PC) {
        printf("the SD card is on the PC: 'sd sapi' first\n");
        return;
    }
    if (fwupdate_busy()) {              // it restarts into the new firmware by itself, or 'dpi update stop' first
        printf("a firmware update runs ('dpi update'): it restarts the DPI itself; 'dpi update stop' to end it\n");
        return;
    }
    if (argc && sh_is(argv[0], "cold")) {   // as at power on: SAPI waits for the cards, then a reset (dpi_bus.h)
        board_request_cold();
        printf("cold: SAPI waits in WAIT until the cards run, then it is reset\n");
    }
    // plan 9f stage 3 (2026-10-26): the Z80 runs on meanwhile, the emulated ports float and what it writes to them is
    // lost (a RAM disk address, a sector): the DPI cannot hold it over its own restart (WAIT is a pin of the Pico)
    printf("restarting the DPI in 1 s: the files go to the SD card first; SAPI keeps running, the emulated cards\n"
           "are away for about 1.5 s and try to come back as SAPI left them (reset SAPI to be sure); both COM ports\n"
           "come back (the terminal may need to connect again). Do it while SAPI is idle: a program that uses the\n"
           "emulated cards meanwhile reads a floating bus and its writes to them are lost\n");
    // Later, from the main loop: the answer to the web goes out first. Restarting inside the request left the
    // browser without an answer, and Chrome sent the same POST again as soon as the DPI was back, over and over
    // for minutes (2026-10-17: a dozen restarts after 'Disable and restart' on the web).
    commands_restart_soon();
}

void commands_restart_soon(void) {
    restart_at = make_timeout_time_ms(1000);
    restart_due = true;
}

static uint32_t update_base;            // a new firmware is written: the restart goes into its partition

void commands_poll(void) {
    if (fwupdate_take_reset() && dpi_bus_sapi_running()) {
        sapi_reset_pulse();             // a held update failed: SAPI stood too long, its DRAM or map is gone
        config_log("firmware update failed while SAPI was held: SAPI reset");
    }
    if (flashop_take_reset() && dpi_bus_sapi_running()) sapi_reset_pulse();     // bought with SAPI held (flashop.h)
    if (!update_base && fwupdate_reboot_base()) {   // also when another restart waits: it goes into the new partition
        update_base = fwupdate_reboot_base();
        if (!restart_due) commands_restart_soon();
    }
    if (!restart_due || !time_reached(restart_at)) return;
    if (fwupdate_busy() && !update_base) return;    // a restart asked meanwhile waits for the end of the update
    debug_release();                    // page 0 and the breakpoints back to the program, it goes on
    dpi_sd_leaving();                   // RAM disk, diskettes, tape, disks: written and closed
    warm_save_now();                    // the cards as they are now, for the start (warm.h)
    stdio_flush();
    sleep_ms(200);
    if (update_base) {                  // the bootrom tries the new partition; it buys itself after 3 s (flashop.h)
        rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, 10, update_base, 0);
    }
    watchdog_reboot(0, 0, 10);
    while (true) tight_loop_contents();
}

// dpi update [file [hold] | stop]: a new firmware from the SD card into the other partition (common/fwupdate.h);
// hold: SAPI stands for the whole update and is reset afterwards (so anyway with DRAM or a mapped memory window)
static void c_dpi_update(int argc, char **argv, char *raw) {
    (void)raw;
    bool hold = argc == 2 && sh_is(argv[1], "hold");
    if (argc > 2 || (argc == 2 && !hold)) {
        sh_usage("dpi update");
        return;
    }
    if (argc && sh_is(argv[0], "stop")) {
        fwupdate_stop();
    } else if (argc) {
        char p[96];
        snprintf(p, sizeof(p), "%s%s", argv[0][0] == '/' ? "" : "/DPI/UPDATE/", argv[0]);
        const char *e = NULL;
        if (restart_due) e = "the DPI restarts already";
        if (!e && !fwupdate_start(p, hold, &e)) e = e ? e : "cannot start";
        if (e) {
            printf("%s\n", e);
            return;
        }
    }
    uint32_t quick;
    const char *found = fwupdate_auto_result(&quick);
    sh_head("update", "%s", fwupdate_state());
    sh_line("this firmware", "%s", fwupdate_mark());
    sh_line("at the start", quick ? "%s: %s (%lu ms)" : "%s: %s", fwupdate_auto_path(), found,
            (unsigned long)(quick / 1000u));
}
static void c_ports(int argc, char **argv, char *raw) { UNUSED; devio_print_ports(); }

// disk: PMD32-SD (pmd) and RPD-1 (rpd)
FORWARD(c_pmd, cards_pmd_command, "")
FORWARD(c_rpd, rpd1_command, "")
static void c_disk(int argc, char **argv, char *raw) {
    UNUSED;
    cards_pmd_command(NULL);
    rpd1_command(NULL);
#if defined(DPI_BOARD_DPI1)
    fdc_print();
#endif
}
static void c_disk_list(int argc, char **argv, char *raw) {
    UNUSED;
    static char b[8] = "list";
    cards_pmd_command(b);
}
static void c_disk_flush(int argc, char **argv, char *raw) {
    UNUSED;
    static char b[8] = "flush";
    rpd1_command(b);
}
// disk mount|eject pmd|rpd <drive> ...: the rest of the line after the unit goes to the unit
static void disk_unit(const char *what, int argc, char **argv, char *raw) {
    bool pmd = argc > 0 && sh_is(argv[0], "pmd"), rpd = argc > 0 && sh_is(argv[0], "rpd");
    bool fdc = argc > 0 && (sh_is(argv[0], "fdc") || sh_is(argv[0], "mfc"));
    if ((!pmd && !rpd && !fdc) || argc < 2) {
        sh_usage(what[0] == 'm' ? "disk mount" : "disk eject");
        return;
    }
    while (*raw && *raw != ' ') raw++;
    while (*raw == ' ') raw++;
    static char b[160];
    snprintf(b, sizeof(b), "%s %s", what, raw);
    if (pmd) cards_pmd_command(b);
#if defined(DPI_BOARD_DPI1)
    else if (fdc) fdc_command(b);
#endif
    else rpd1_command(b);
}
static void c_disk_mount(int argc, char **argv, char *raw) { disk_unit("mount", argc, argv, raw); }
static void c_disk_eject(int argc, char **argv, char *raw) { disk_unit("eject", argc, argv, raw); }

FORWARD(c_tape, dsm1_tape_command, "")
FORWARD(c_tape_load, dsm1_tape_command, "load")
FORWARD(c_tape_new, dsm1_tape_command, "new")
FORWARD(c_tape_eject, dsm1_tape_command, "eject")
FORWARD(c_tape_rewind, dsm1_tape_command, "rewind")
FORWARD(c_tape_wp, dsm1_tape_command, "wp")

// ramdisk: the emulated one (an image on the SD card) and the real ZRD-1V in the rack (bus master: backup, load)
static bool real_card_shadowed(void) {      // the emulation answers on the ports of the real card
    return ramdisk_on() && ramdisk_base() == zrd_base();
}
static void ramdisk_show(void) {
    rmd1_print();
    ramdisk_print();
    if (ramdisk_on()) rdhex_print();
    if (!real_card_shadowed() || zrdhw_busy() || sh_detail()) zrdhw_print();
}
static void c_ramdisk(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc && sh_is(argv[0], "flush")) ramdisk_flush();       // the old 'zrd flush'
    ramdisk_show();
}
// before new firmware (tools/load.py): changes to the SD card, the state of the cards to /DPI/WARM.BIN (warm.h)
static void c_dpi_keep(int argc, char **argv, char *raw) {
    UNUSED;
    if (debug_active()) printf("the debugger lets go first (the program goes on, no breakpoints)\n");
    debug_release();
    static char b[8] = "flush";
    rpd1_command(b);
    if (ramdisk_on()) ramdisk_flush();
    printf("%s\n", warm_save_file() ? "the state of the cards is in /DPI/WARM.BIN" : "no state written");
}
static void c_ramdisk_evict(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc && sh_is(argv[0], "lru")) ramdisk_evict_clean(false, 0);
    else if (argc && sh_is(argv[0], "clean")) ramdisk_evict_clean(true, argc > 1 ? atoi(argv[1]) : 0);
    else printf("ramdisk evict lru | clean [N: among the oldest 1/N, 2-64]\n");
    ramdisk_print();
}
static void c_ramdisk_flush(int argc, char **argv, char *raw) {
    UNUSED;
    if (!ramdisk_on()) {
        printf("no emulated RAM disk (DPI.INI [card.zrd])\n");
        return;
    }
    ramdisk_flush();
    ramdisk_print();
}

static void c_wifi(int argc, char **argv, char *raw) { UNUSED; wifi_print_status(); }
static void c_wifi_scan(int argc, char **argv, char *raw) { UNUSED; wifi_scan(); }
static void c_wifi_connect(int argc, char **argv, char *raw) {
    UNUSED;
    printf("%s\n", wifi_auto() ? "connecting in the background, from the first network" :
           "no [wifi] ssid/password on the SD card");
}
// wifi add [name]: a network into /DPI/SECRET.INI from the list of those in range (or a hidden one by its name), its
// password typed hidden (2026-12-05, Martin: the USB console only, the network never writes SECRET.INI)
static wifi_ap_t aps[24];
static int n_aps;
static char add_name[33];

static void add_password(const char *pw) {
    if (!pw || !pw[0]) {
        printf("cancelled, nothing saved\n");
        return;
    }
    char key[12];
    const char *e = wifi_save(add_name, pw, key, sizeof(key));
    if (e) {
        printf("%s%s%s\n", sh_red(), e, sh_off());
        return;
    }
    printf("saved in /DPI/SECRET.INI as %s; connecting from the first network ('wifi' shows how it goes)\n", key);
    wifi_auto();
}

static void add_pick(const char *a) {
    if (!a || !a[0]) {
        printf("cancelled\n");
        return;
    }
    char *end;
    long n = strtol(a, &end, 10);
    if (!*end && n >= 1 && n <= n_aps) {
        if (aps[n - 1].open) {
            printf("'%s' is an open network: the DPI connects only to networks with a password (WPA2)\n", aps[n - 1].ssid);
            return;
        }
        snprintf(add_name, sizeof(add_name), "%s", aps[n - 1].ssid);
    } else {
        snprintf(add_name, sizeof(add_name), "%s", a);      // a hidden network by its name
    }
    static char q[80];
    snprintf(q, sizeof(q), "password for '%.32s' (Enter = cancel): ", add_name);
    shell_ask(q, true, add_password);
}

static bool console_only(void) {
    if (shell_usb()) return true;
    printf("only on the USB console: over the network the DPI never writes /DPI/SECRET.INI\n");
    return false;
}

static void c_wifi_add(int argc, char **argv, char *raw) {
    UNUSED;
    if (!console_only()) return;
    if (usb_disk_state() == USB_DISK_PC) {
        printf("the SD card is on the PC: 'sd sapi' first\n");
        return;
    }
    if (argc) {                         // a hidden network by its name ("..." for a name with spaces)
        add_pick(argv[0]);
        return;
    }
    printf("looking for networks (up to 10 s) ...\n");
    n_aps = wifi_scan_list(aps, (int)(sizeof(aps) / sizeof(aps[0])));
    if (n_aps < 0) {
        printf("no Wi-Fi, or the scan did not start\n");
        return;
    }
    if (!n_aps) {
        printf("no network in range; a hidden one: wifi add <name>\n");
        return;
    }
    for (int i = 0; i < n_aps; i++) {
        printf("  %2d  %-32s  ch %2u  %4d dBm  %s\n", i + 1, aps[i].ssid, aps[i].channel, aps[i].rssi,
               aps[i].open ? "open (not supported)" : "password");
    }
    shell_ask("network: its number, or the name of a hidden one (Enter = cancel): ", false, add_pick);
}

// wifi forget <name>|<key>: a network out of /DPI/SECRET.INI
static void c_wifi_forget(int argc, char **argv, char *raw) {
    UNUSED;
    if (!console_only()) return;
    if (!argc) {
        sh_usage("wifi forget");
        return;
    }
    char key[12];
    const char *e = wifi_forget(argv[0], key, sizeof(key));
    if (e) printf("%s\n", e);
    else printf("removed from /DPI/SECRET.INI (%s and its password); it stays connected until the next connection\n", key);
}

// wifi fake <ssid> [password] | off: test of more networks, one in front of those of SECRET.INI (until the restart)
static void c_wifi_fake(int argc, char **argv, char *raw) {
    UNUSED;
    if (!argc) {
        sh_usage("wifi fake");
        return;
    }
    bool off = !strcmp(argv[0], "off");
    wifi_fake(off ? NULL : argv[0], argc > 1 ? argv[1] : NULL);
    printf("%s\n", off ? "test network off; 'wifi connect' connects from the first network of the SD card" :
           "test network in front of the list; 'wifi connect' tries it first");
}
static void c_wifi_drop(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc != 1) {
        sh_usage("wifi drop");
        return;
    }
    wifi_drop((uint32_t)strtoul(argv[0], NULL, 10));
    wifi_print_status();
}
static void c_wifi_watch(int argc, char **argv, char *raw) {    // wifi watch [<ip>|deaf [s]]: test of the checks
    (void)raw;
    wifi_watch(argc ? argv[0] : NULL, argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 0);
    wifi_print_status();
}

static void c_net(int argc, char **argv, char *raw) { UNUSED; netgame_print(); }
static void c_ftp(int argc, char **argv, char *raw) { UNUSED; ftpd_print(); }
static void c_net_relay(int argc, char **argv, char *raw) {      // net relay <host> [port] [ws|tcp]
    (void)raw;
    if (argc < 1) {
        sh_usage("net relay");
        return;
    }
    bool ws = !(argc > 2 && sh_is(argv[2], "tcp"));
    netgame_config(argv[0], argc > 1 ? (uint16_t)strtoul(argv[1], NULL, 10) : (ws ? 80 : 8766), ws);
    netgame_print();
}
static void c_ngame(int argc, char **argv, char *raw) {          // the old 'ngame [relay ...]'
    if (argc && sh_is(argv[0], "relay")) c_net_relay(argc - 1, argv + 1, raw);
    else netgame_print();
}
static void c_net_get(int argc, char **argv, char *raw) {
    (void)raw;
    cmd_tget(argc > 0 ? argv[0] : NULL, argc > 1 ? argv[1] : NULL);
}

// sd: the card for SAPI or for the PC, errors; the tests in expert mode
static void c_sd(int argc, char **argv, char *raw) {
    UNUSED;
    if (!sd_mounted) sh_head("SD card", "%snone%s (or it did not mount at the start)", sh_red(), sh_off());
    else if (usb_disk_state() == USB_DISK_PC) sh_head("SD card", "on the PC as a USB disk ('sd sapi' takes it back)");
    else sh_head("SD card", "with SAPI ('sd pc' lends it to the PC as a USB disk)");
    if (sd_mounted && usb_disk_state() != USB_DISK_PC && !sd_health_trouble()) {
        sh_line("volume", "%s", volume(true));
    }
    sd_health_print();
}
static void sd_lend(bool pc) {
    // through the repository, as DPI.COM does: its file and directory are closed first
    uint8_t s[4];
    repo_out(0, 0xB0);
    repo_out(1, pc ? 1 : 0);
    read_status(s);
    if (s[0] & REPO_ST_ERROR) {
        if (!pc && s[2] == REPO_ERR_BUSY) {
            printf("the PC wrote to the card %lu ms ago: let Windows finish, then try again\n",
                   (unsigned long)usb_disk_write_ago_ms());
        } else {
            printf("SDCARD: error %u%s\n", s[2], s[2] == REPO_ERR_BUSY ? " (no PC on the USB)" : "");
        }
    } else if (s[0] & REPO_ST_DOUTRQ) {
        repo_in(1);
    }
    usb_print();
}
void commands_sd_lend(bool pc) {
    sd_lend(pc);
}
static void c_sd_pc(int argc, char **argv, char *raw) { UNUSED; sd_lend(true); }
static void c_sd_sapi(int argc, char **argv, char *raw) { UNUSED; sd_lend(false); }
static void c_sdcard(int argc, char **argv, char *raw) {        // the old 'sdcard [pc|sapi]'
    (void)raw;
    if (argc && (sh_is(argv[0], "pc") || sh_is(argv[0], "sapi"))) sd_lend(sh_is(argv[0], "pc"));
    else usb_print();
}
static void c_sd_spi(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc != 1) {
        sh_usage("sd spi");
        return;
    }
    sd_health_spi_mhz(strtof(argv[0], NULL));
    sd_health_print();
}
static void c_sd_reinit(int argc, char **argv, char *raw) {
    UNUSED;
    printf("restart: %s\n", sd_health_restart() ? "the card answers" : "FAILED");
    sd_health_print();
}
static void c_sd_test(int argc, char **argv, char *raw) { UNUSED; sd_health_test(); sd_health_print(); }
static void c_sd_probe(int argc, char **argv, char *raw) { UNUSED; sd_health_probe(); sd_health_print(); }
static void c_sd_stress(int argc, char **argv, char *raw) {
    (void)raw;
    sd_health_stress(argc ? (unsigned)strtoul(argv[0], NULL, 10) : 30);
    sd_health_print();
}

static void c_usb(int argc, char **argv, char *raw) { UNUSED; usb_print(); }
static void c_usb_reconnect(int argc, char **argv, char *raw) { UNUSED; usb_reconnect(); usb_print(); }

static void c_config(int argc, char **argv, char *raw) {
    UNUSED;
    print_problems();
    config_print();
}
// who is on the other end of each line: the emulated serial cards, the console
static void c_printer(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc && sh_is(argv[0], "off")) {
        printer_set(-1);
        printf("printer: off (until a restart; DPI.INI [printer] port= stays)\n");
        return;
    }
    if (argc && sh_is(argv[0], "on")) {
        uint32_t p = 3;
        if (argc > 1 && !config_num(argv[1], 255, &p)) {
            printf("printer on [port]: a port, 03h by default\n");
            return;
        }
        printer_set((int)p);
        printf("printer: listening on %02Xh (until a restart; for good: DPI.INI [printer] port=%02Xh)\n",
               (unsigned)p, (unsigned)p);
        return;
    }
    printer_print();
}

static void c_lines(int argc, char **argv, char *raw) {
    UNUSED;
    sh_head("Lines", "who is on the PC side");
    serline_print_all();
    sh_line("console USB", "%s", stdio_usb_connected() ? "open" : usb_pc() ? "closed" : "no PC");
    if (telnet_port()) {
        const char *p = telnet_peer();
        sh_line("console tel.", "telnet %u (%s%s)", telnet_port(), p[0] ? (telnet_connected() ? "" : "password? ") : "nobody", p);
    }
}
// lines set <port> baud <n> | charset utf-8|binary | xmodem on|off: an emulated DSM-1 line at once, saved in DPI.INI
static void c_lines_set(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 3) {
        printf("usage: lines set <port> baud <50-460800> | charset utf-8|binary | xmodem on|off\n");
        return;
    }
    char *end;
    unsigned long port = strtoul(argv[0], &end, 16);
    if (end == argv[0] || (*end && *end != 'h' && *end != 'H') || port > 0xFF) {
        printf("usage: lines set <port> ...: the port in hex (10, 14h)\n");
        return;
    }
    const char *e = dsm1_line_set((uint8_t)port, argv[1], argv[2]);
    if (e && !strcmp(e, "no emulated DSM-1 line there")) e = dsp1_line_set((uint8_t)port, argv[1], argv[2]);
    if (e) {
        printf("%s\n", e);
        if (strncmp(e, "set now", 7)) return;
    }
    serline_print_all();
}
static void c_config_file(int argc, char **argv, char *raw) { UNUSED; config_print_file(false); }
static void c_config_log(int argc, char **argv, char *raw) {
    (void)raw;
    config_print_log(true, argc && sh_is(argv[0], "all"));
}
static void c_sapi(int argc, char **argv, char *raw) {
    UNUSED;
    sh_head("SAPI", "%s", sapi_short());
}
static void c_sapi_reset(int argc, char **argv, char *raw) {
    UNUSED;
    if (!dpi_bus_sapi_running()) {
        printf("SAPI is not running, nothing to do\n");
        return;
    }
    sapi_reset_pulse();
    printf("SAPI reset\n");
}

// repo: the Repository API as from the Z80
static void c_repo(int argc, char **argv, char *raw) { (void)argc, (void)argv; cmd_repo(raw); }
static void c_repo_dir(int argc, char **argv, char *raw) { (void)argc, (void)argv; cmd_dir(0x41, raw[0] ? raw : NULL); }
static void c_repo_list(int argc, char **argv, char *raw) { (void)argc, (void)argv; cmd_dir(0x42, raw[0] ? raw : NULL); }
static void c_repo_get(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc != 1) sh_usage("repo get");
    else cmd_rget(argv[0]);
}
static void c_repo_put(int argc, char **argv, char *raw) {      // repo put <path> <text...>
    (void)argv;
    if (argc < 2) {
        sh_usage("repo put");
        return;
    }
    char *path = raw;
    while (*raw && *raw != ' ') raw++;
    if (*raw) *raw++ = 0;
    cmd_rput(path, raw);
}
static void c_repo_big(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc < 1) sh_usage("repo big");
    else cmd_rbig(argv[0], argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 64);
}
static void c_repo_in(int argc, char **argv, char *raw) {
    (void)raw;
    uint8_t off = argc > 0 ? (uint8_t)strtoul(argv[0], NULL, 10) : 0;
    uint32_t n = argc > 1 ? (uint32_t)strtoul(argv[1], NULL, 10) : 1;
    uint8_t b[64];
    if (n > sizeof(b)) n = sizeof(b);
    for (uint32_t i = 0; i < n; i++) b[i] = repo_in(off ? 1 : 0);
    print_bytes(b, n);
}
static void c_repo_out(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc != 2) {
        sh_usage("repo out");
        return;
    }
    repo_out(strtoul(argv[0], NULL, 10) ? 1 : 0, (uint8_t)strtoul(argv[1], NULL, 16));
}
static void c_repo_fixture(int argc, char **argv, char *raw) { UNUSED; cmd_fixture(); }

// bus: pins and counters of the framework
static void c_bus_pins(int argc, char **argv, char *raw) {
    UNUSED;
    dpi_bus_print(dpi_bus_read());
    printf("SAPI running: %s\n", dpi_bus_sapi_running() ? "yes" : "no");
#if defined(DPI_BOARD_DPI1)
    dpi1_monitor_print();
#endif
}
// The LED D3 of the DPI-1 (2026-10-21): what [bus] led says, unless 'bus led on|off' set it by hand ('auto' gives
// it back). Written into the latch U9 only when it changes: each write holds the Z80 for about a microsecond.
static int led_hand = -1, led_now = -1;     // -1: automatic / not written yet

static void led_set(bool on) {
    if (led_now == (int)on) return;
    if (dpi_bus_led(on)) led_now = on;
}

void commands_led_poll(void) {
    if (led_hand >= 0) {                // by hand: until the latch took it (a single try, PB may be busy)
        led_set(led_hand);
        return;
    }
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    if (fwupdate_busy()) {              // a firmware update: 10 Hz, whatever [bus] led says (Martin 2026-12-04)
        led_set((ms / 50u) & 1u);
        return;
    }
    uint8_t w = wifi_state();
    bool on = false;
    switch (dpi_config.led) {
    case CONFIG_LED_STATUS:
        if (config_problems() || sd_health_trouble() || sd_health_errors()) on = (ms / 125u) & 1u;     // 4 Hz
        else if (w == WIFI_CONNECTED) on = true;
        else on = (ms / 1000u) & 1u;                                                                     // 0.5 Hz
        break;
    case CONFIG_LED_WIFI: on = w == WIFI_CONNECTED; break;
    case CONFIG_LED_SAPI: on = dpi_bus_sapi_running(); break;
    default: break;
    }
    led_set(on);
}

int commands_led(void) {
    return led_now;
}

#if defined(DPI_BOARD_DPI1)
static void c_bus_monitor(int argc, char **argv, char *raw) { UNUSED; dpi1_monitor_print(); }
#endif
static void c_bus_led(int argc, char **argv, char *raw) {
    UNUSED;
    bool on = argc > 0 && !strcmp(argv[0], "on"), autom = argc > 0 && !strcmp(argv[0], "auto");
    if (argc < 1 || (!on && !autom && strcmp(argv[0], "off"))) {
        printf("bus led on|off|auto (now %s, by %s)\n", led_now > 0 ? "on" : "off", led_hand >= 0 ? "hand" : "[bus] led");
        return;
    }
    if (autom) {
        led_hand = -1;
        return;
    }
#if !defined(DPI_BOARD_DPI1)
    printf("no LED of its own on this card\n");
    return;
#endif
    led_hand = on;                      // the main loop writes it (commands_led_poll), now or a pass later
    led_set(on);
}
static void c_bus_btn(int argc, char **argv, char *raw) {
    UNUSED;
    bool lng = argc > 0 && !strcmp(argv[0], "long");
    if (argc < 1 || (!lng && strcmp(argv[0], "short"))) {
        printf("bus btn short|long\n");
        return;
    }
    button_press(lng);
}
static void c_bus_nmi(int argc, char **argv, char *raw) {
    UNUSED;
    if (!dpi_bus_sapi_running()) {
        printf("SAPI is not running\n");
        return;
    }
    if (debug_stopped()) {
        printf("the program is stopped by the debugger: 'debug go' first\n");
        return;
    }
    printf(dpi_bus_nmi() ? "NMI: the Z80 goes to 0066h\n" : "no NMI on this card (or the wrong board)\n");
}
// bus int0 [n] [vector]: n interrupts on /INT0, each held until /INTA (at most 10 ms), 1 ms apart; with a vector
// (hex) the DPI-1 drives it in the INTA cycle (IM 2)
static void c_bus_int0(int argc, char **argv, char *raw) {
    UNUSED;
    if (!dpi_bus_sapi_running()) {
        printf("SAPI is not running\n");
        return;
    }
    int n = argc > 0 ? atoi(argv[0]) : 1, ok = 0, max = 0;
    int vector = argc > 1 ? (int)(strtoul(argv[1], NULL, 16) & 0xFFu) : -1, late = 0;
    uint32_t sum = 0;
    for (int i = 0; i < n; i++) {
        int t = dpi_bus_int0_vector(10000, vector);
        if (t == -2) {
            printf(vector < 0 ? "no /INT0 on this card (or the wrong board)\n" : "a vector: the DPI-1 only\n");
            return;
        }
        if (t == -3) {
            printf("not now: the vector needs devio1 (not the memory window, RAM-1V or 'bus cycles all')\n");
            return;
        }
        if (t == -4) {
            late++;
            t = 0;
        }
        if (t >= 0) {
            ok++;
            sum += (uint32_t)t;
            if (t > max) max = t;
        }
        serve_for_ms(1);
    }
    printf("%d of %d interrupts answered by /INTA", ok, n);
    if (ok) printf(" (/INT0 -> /INTA %lu us on average, at most %d us)", (unsigned long)(sum / (uint32_t)ok), max);
    printf("%s\n", ok < n ? "; the others: no /INTA within 10 ms (DI?)" : "");
    if (late) printf("%d of them came before the DPI watched for /INTA: the vector may have been late\n", late);
}
// bus holdtest [n] [us]: experiment for plan 9f (bm_hold_from_wait), n times 20 ms apart
static void c_bus_holdtest(int argc, char **argv, char *raw) {
    UNUSED;
    int n = argc > 0 ? atoi(argv[0]) : 10;
    uint32_t us = argc > 1 ? (uint32_t)atoi(argv[1]) : 20;
    if (n < 1 || n > 1000 || us > 100000) {
        printf("usage: bus holdtest [n 1-1000] [us 0-100000]\n");
        return;
    }
    int ok = 0;
    uint32_t lo = ~0u, hi = 0, sum = 0;
    const char *last_err = NULL;
    for (int i = 0; i < n; i++) {
        uint32_t ns = 0;
        const char *err = bm_hold_from_wait(us, &ns);
        if (err) last_err = err;
        else {
            ok++;
            sum += ns;
            if (ns < lo) lo = ns;
            if (ns > hi) hi = ns;
        }
        serve_for_ms(20);
    }
    printf("%d of %d: /HLDA after WAIT released (held %lu us) in %lu-%lu ns, average %lu ns%s%s\n", ok, n,
           (unsigned long)us, (unsigned long)(ok ? lo : 0), (unsigned long)hi, (unsigned long)(ok ? sum / ok : 0),
           last_err ? "; last error: " : "", last_err ? last_err : "");
}

#if defined(DPI_BOARD_DPI1)
// bus cycles [all]: the cycles per second, by kind (all: memory cycles too, measured for 100 ms; the emulated
// ports do not answer meanwhile)

static void c_bus_cycles(int argc, char **argv, char *raw) {
    UNUSED;
    bool all = argc > 0 && !strcmp(argv[0], "all");
    uint32_t ms = all ? 100 : 1000, k = 1000 / ms;
    if (all) sniffer_mode_all(true);
    sniffer_counts_t a = sniffer_counts();
    serve_for_ms(ms);
    sniffer_counts_t b = sniffer_counts();
    if (all) sniffer_mode_all(false);
    printf("per second: M1 %lu, memory reads %lu, writes %lu, IN %lu, OUT %lu%s\n", (unsigned long)((b.m1 - a.m1) * k),
           (unsigned long)((b.mem_r - a.mem_r) * k), (unsigned long)((b.mem_w - a.mem_w) * k),
           (unsigned long)((b.io_r - a.io_r) * k), (unsigned long)((b.io_w - a.io_w) * k),
           all ? " (100 ms, emulated ports off meanwhile)" : "");
    printf("lost (FIFO full) %lu, broken %lu, cut off %lu, watchdog %lu (since the start: %lu, %lu, %lu, %lu)\n",
           (unsigned long)(b.lost - a.lost), (unsigned long)(b.broken - a.broken), (unsigned long)(b.cut - a.cut),
           (unsigned long)(b.watchdog - a.watchdog), (unsigned long)b.lost, (unsigned long)b.broken,
           (unsigned long)b.cut, (unsigned long)b.watchdog);
    printf("resets of SAPI seen (/RES low): %lu since the start\n", (unsigned long)b.resets);
    if (sh_detail() && b.cut) {
        const volatile uint32_t *pc = sniffer_cut_pcs();
        printf("cut off at the program counter:");
        for (int i = 0; i < 32; i++) {
            if (pc[i]) printf(" %d:%lu", i, (unsigned long)pc[i]);
        }
        printf("\n");
    }
    if (sh_detail() && b.broken) {
        const volatile uint32_t *k = sniffer_broken_kinds();
        printf("broken by kind: two addresses %lu, data without address %lu, strobes already high %lu, write lost %lu\n",
               (unsigned long)k[0], (unsigned long)k[1], (unsigned long)k[2], (unsigned long)k[3]);
        printf("strobes already high, the last ones (A15-A0 /MR /MW /IOR /IOW /M1):");
        for (int i = 4; i < 12; i++) {
            uint32_t w = k[i];
            printf(" %04lX:%u%u%u%u%u", (unsigned long)(w >> 16), (unsigned)(w >> 11) & 1u, (unsigned)(w >> 12) & 1u,
                   (unsigned)(w >> 13) & 1u, (unsigned)(w >> 14) & 1u, (unsigned)(w >> 15) & 1u);
        }
        printf("\n");
    }
}

// bus peek <addr> [n]: n bytes (up to 256) of the memory of SAPI as bus master; the Z80 stops for that while
static void c_bus_peek(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 1) {
        printf("bus peek <addr> [n]\n");
        return;
    }
    uint16_t a = (uint16_t)strtoul(argv[0], NULL, 16);
    int n = argc > 1 ? (int)strtoul(argv[1], NULL, 0) : 64;
    if (n < 1) n = 1;
    if (n > 256) n = 256;
    static uint8_t buf[256];
    bm_init();
    const char *err = bm_begin_retry(2000);
    if (err) {
        printf("%s\n", err);
        return;
    }
    for (int i = 0; i < n; i++) buf[i] = bm_mem_read((uint16_t)(a + i));
    err = bm_end();
    bm_times_t t = bm_last_times();
    for (int i = 0; i < n; i += 16) {
        printf("%04X:", (unsigned)(uint16_t)(a + i));
        for (int j = i; j < i + 16 && j < n; j++) printf(" %02X", buf[j]);
        printf("\n");
    }
    printf("bus held %lu us (/HOLD -> /HLDA %lu ns)%s%s\n", (unsigned long)(t.held_ns / 1000),
           (unsigned long)t.grant_ns, err ? ", " : "", err ? err : "");
}

// debug [stop|go|step|over|to <addr>|set <reg> <hex>|break <addr> [if <cond>] [every <n>]|clear <addr>|all]: the
// light debugger (debug.h): stop the program of SAPI by NMI, its registers, change one, go on; breakpoints (with a
// condition, every n-th), steps, a loop as one, on to an address
static void c_debug(int argc, char **argv, char *raw) {
    (void)raw;
    const char *e = NULL;
    if (argc && sh_is(argv[0], "stop")) e = debug_stop();
    else if (argc && sh_is(argv[0], "go")) e = debug_go();
    else if (argc && sh_is(argv[0], "step")) e = debug_step(false);
    else if (argc && sh_is(argv[0], "over")) e = debug_step(true);
    else if (argc >= 2 && sh_is(argv[0], "to")) e = debug_to((uint16_t)strtoul(argv[1], NULL, 16));
    else if (argc >= 3 && sh_is(argv[0], "set")) e = debug_set(argv[1], (uint32_t)strtoul(argv[2], NULL, 16));
    else if (argc >= 2 && sh_is(argv[0], "break")) {
        const char *cond = NULL;
        uint32_t every = 0;
        for (int i = 2; i + 1 < argc && !e; i += 2) {       // if <cond>, every <n> (count <n> as well)
            if (sh_is(argv[i], "if")) cond = argv[i + 1];
            else if (sh_is(argv[i], "every") || sh_is(argv[i], "count")) every = (uint32_t)strtoul(argv[i + 1], NULL, 10);
            else e = "debug break <addr> [if <cond>] [every <n>]: cond like A=03, HL>=2000, (HL)<>FF, (9000)=00";
        }
        if (!e) e = debug_break_if((uint16_t)strtoul(argv[1], NULL, 16), cond, every);
    } else if (argc >= 2 && sh_is(argv[0], "clear")) {
        e = debug_clear(sh_is(argv[1], "all") ? -1 : (int32_t)(strtoul(argv[1], NULL, 16) & 0xFFFF));
    } else if (argc) {
        e = "debug [stop | go | step | over | to <addr> | set <reg> <hex> | break <addr> [if <cond>] [every <n>] | "
            "clear <addr>|all]";
    }
    if (e) printf("%s\n", e);
    debug_print();
}

// bus dump <addr> [n] [map]: n bytes (up to 4 KB, default 256) of the memory of SAPI, hex and text (ASCII, the Czech
// letters of KOI-8cs2 at C0h-FFh); F800h on with the slow strobe (AND-1V), map (bits 7-6 of 63h, e.g. C0) switched
// for the time (CGA-1V); memweb.h
static void c_bus_dump(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 1) {
        printf("bus dump <addr> [n] [map]   (n up to 4096, default 256; map: 63h bits 7-6, e.g. C0 for the CGA-1V)\n");
        return;
    }
    static uint8_t d[4096];
    uint32_t a = strtoul(argv[0], NULL, 16), n = argc > 1 ? strtoul(argv[1], NULL, 0) : 256;
    int map = argc > 2 ? (int)(strtoul(argv[2], NULL, 16) & 0xC0u) : -1;
    if (n < 1) n = 1;
    if (n > sizeof(d)) n = sizeof(d);
    if (a > 0xFFFFu) a = 0xFFFFu;
    if (n > 0x10000u - a) n = 0x10000u - a;
    const char *err = memweb_read(map, (uint16_t)a, d, n);
    if (err) {
        printf("%s\n", err);
        return;
    }
    for (uint32_t i = 0; i < n; i += 16) {
        char txt[16 * 3 + 1];                           // a Czech letter is 2 bytes of UTF-8
        size_t t = 0;
        uint32_t k = n - i < 16 ? n - i : 16;
        printf("%04lX:", (unsigned long)(a + i));
        for (uint32_t j = 0; j < 16; j++) {
            if (j < k) printf(" %02X", d[i + j]);
            else printf("   ");
            if (j >= k) continue;
            uint8_t b = d[i + j];
            char u[4] = ".";
            if (b >= 0x20 && b < 0x7F) {
                u[0] = (char)b;
            } else if (b >= 0xC0) {                     // KOI-8cs2; an empty position gives '_'
                uint8_t one[2] = {b, 0};
                koi8_to_utf8(one, u, sizeof(u));
                if (!strcmp(u, "_")) strcpy(u, ".");
            }
            for (char *c = u; *c; c++) txt[t++] = *c;
        }
        txt[t] = 0;
        printf("  %s\n", txt);
    }
    if (map >= 0) printf("(63h bits 7-6 = %02X while read)\n", map);
}

// bus poke <addr> <byte> [byte ...]: write the memory of SAPI as bus master, read it back
static void c_bus_poke(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 2) {
        printf("bus poke <addr> <byte> [byte ...]\n");
        return;
    }
    uint16_t a = (uint16_t)strtoul(argv[0], NULL, 16);
    int n = argc - 1 > 64 ? 64 : argc - 1;
    uint8_t v[64], back[64];
    for (int i = 0; i < n; i++) v[i] = (uint8_t)strtoul(argv[1 + i], NULL, 16);
    bm_init();
    const char *err = bm_begin_retry(2000);
    if (err) {
        printf("%s\n", err);
        return;
    }
    for (int i = 0; i < n; i++) bm_mem_write((uint16_t)(a + i), v[i]);
    for (int i = 0; i < n; i++) back[i] = bm_mem_read((uint16_t)(a + i));
    err = bm_end();
    int bad = 0;
    for (int i = 0; i < n; i++) bad += back[i] != v[i];
    printf("%d byte%s written at %04Xh, read back: %s%s%s\n", n, n == 1 ? "" : "s", a,
           bad ? "DIFFERENT" : "the same", err ? ", " : "", err ? err : "");
}

// bus load <file> [addr]: a file from the SD card into the memory of SAPI (.HEX: its addresses; else binary from
// addr, default 0100h); every piece read back
static void c_bus_load(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 1) {
        printf("bus load <file> [addr]   (.HEX with its addresses, else binary from addr, default 0100)\n");
        return;
    }
    uint16_t lo;
    uint32_t hi, start;
    const char *err = sapimem_load(argv[0], argc > 1 ? (uint16_t)strtoul(argv[1], NULL, 16) : 0x100, &lo, &hi, &start);
    if (err) printf("%s: %s\n", argv[0], err);
    else printf("%04X-%04lX loaded (start %04lX)\n", lo, (unsigned long)(hi - 1), (unsigned long)start);
}

// bus go <addr>: start a program in the memory of SAPI by NMI (JP addr at 0066h for a moment)
static void c_bus_go(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 1) {
        printf("bus go <addr>\n");
        return;
    }
    uint16_t a = (uint16_t)strtoul(argv[0], NULL, 16);
    const char *err = sapimem_go(a);
    if (err) printf("%s\n", err);
    else printf("started at %04Xh by NMI (interrupts off, the stack of the interrupted program)\n", a);
}

// bus run <file.COM>|- [arguments]: a CP/M program from the SD card (or '-': already at 0100h, up to the CCP)
// started by NMI as if typed at the CCP prompt (sapimem_cpm_start). Only while the CCP waits for a command.
static void c_bus_run(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 1) {
        printf("bus run <file.COM>|- [arguments]\n");
        return;
    }
    uint16_t top;
    const char *err = sapimem_cpm_tpa(&top);
    uint16_t lo = 0x100;
    uint32_t hi = top - SAPIMEM_CPM_STUB, start;    // '-': whatever is there, up to the stub
    if (!err && strcmp(argv[0], "-")) {
        FILINFO fi;
        FRESULT fr = f_stat(argv[0], &fi);
        if (fr != FR_OK) err = FRESULT_str(fr);
        else if (0x100u + fi.fsize + SAPIMEM_CPM_STUB > top) err = "does not fit under the CCP";
        else err = sapimem_load(argv[0], 0x100, &lo, &hi, &start);
    }
    if (!err) err = sapimem_cpm_start(argc - 1, argv + 1, hi);
    if (err) {
        printf("%s\n", err);
        return;
    }
    printf("%s at 0100h, started by NMI (the CCP at %04Xh)\n", strcmp(argv[0], "-") ? argv[0] : "the program", top);
}

// bus map <b7b6> peek <addr> [n] | poke <addr> <bytes...> | fill <addr> <len> <byte>: the memory of SAPI with
// MAP1/MAP2 switched for a moment through port 63h (sapimem_mapped; CGA-1V of the author: map C0, C000h)
static void c_bus_map(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc < 3) {
        printf("bus map <63h bits 7-6, e.g. C0; FF: as now> peek <addr> [n] | poke <addr> <bytes...> | fill <addr> <len> "
               "<byte> | probe <addr> [n] [slow]\n");
        return;
    }
    if (!strcmp(argv[1], "probe")) {    // each byte with the bus charged to 00h and FFh: memory, or an empty bus?
        uint8_t map = (uint8_t)strtoul(argv[0], NULL, 16), pa[64], pb[64], seen = 0;
        uint32_t a = strtoul(argv[2], NULL, 16), n = argc > 3 ? strtoul(argv[3], NULL, 0) : 16;
        if (n > 64) n = 64;
        const char *err = sapimem_probe(map, (uint16_t)a, 1, n, argc > 4 && !strcmp(argv[4], "slow"), pa, pb, &seen);
        for (uint32_t i = 0; !err && i < n; i += 8) {
            printf("%04lX:", (unsigned long)(a + i));
            for (uint32_t j = i; j < i + 8 && j < n; j++) printf(" %02X/%02X%c", pa[j], pb[j], pa[j] == pb[j] ? ' ' : '*');
            printf("\n");
        }
        printf("charged 00h/FFh, * = differs (no memory drives it); MAP1=%u MAP2=%u%s%s\n", seen & 1u, seen >> 1,
               err ? ": " : "", err ? err : "");
        return;
    }
    uint8_t map = (uint8_t)strtoul(argv[0], NULL, 16);
    uint32_t a = strtoul(argv[2], NULL, 16);
    static uint8_t w[1024], d[1024];
    uint8_t seen = 0;
    const char *err = NULL;
    if (!strcmp(argv[1], "peek")) {
        uint32_t n = argc > 3 ? strtoul(argv[3], NULL, 0) : 64;
        if (n > 256) n = 256;
        err = sapimem_mapped(map, (uint16_t)a, NULL, d, n, &seen);
        for (uint32_t i = 0; !err && i < n; i += 16) {
            printf("%04lX:", (unsigned long)(a + i));
            for (uint32_t j = i; j < i + 16 && j < n; j++) printf(" %02X", d[j]);
            printf("\n");
        }
    } else if (!strcmp(argv[1], "poke") && argc > 3) {
        uint32_t n = (uint32_t)(argc - 3);
        for (uint32_t i = 0; i < n; i++) w[i] = (uint8_t)strtoul(argv[3 + i], NULL, 16);
        err = sapimem_mapped(map, (uint16_t)a, w, d, n, &seen);
        if (!err && memcmp(w, d, n)) err = "read back DIFFERENT";
    } else if (!strcmp(argv[1], "fill") && argc > 4) {
        uint32_t len = strtoul(argv[3], NULL, 16), bad = 0;
        memset(w, (int)strtoul(argv[4], NULL, 16), sizeof(w));
        for (uint32_t done = 0; done < len && !err; done += sizeof(w)) {
            uint32_t n = len - done < sizeof(w) ? len - done : sizeof(w);
            err = sapimem_mapped(map, (uint16_t)(a + done), w, d, n, &seen);
            for (uint32_t i = 0; !err && i < n; i++) bad += d[i] != w[i];
        }
        if (!err && bad) printf("%lu bytes read back different\n", (unsigned long)bad);
    } else {
        printf("bus map <b7b6> peek|poke|fill ...\n");
        return;
    }
    printf("MAP1=%u MAP2=%u while switched (U6)%s%s\n", seen & 1u, seen >> 1, err ? ": " : "", err ? err : "");
}

// bus win [on|off | fill <byte> | load <file> | peek <addr> [n] | text <addr> <text>]: the memory window
// (memwin.h): 16 KB of the DPI at C000h-FFFFh while the Z80 has OUT 63h with MAP1 = H, MAP2 = L
static void c_bus_win(int argc, char **argv, char *raw) {
    UNUSED;
    uint8_t *m = memwin_data();
    if (!m) {
        printf("no memory window: the RAM disk cache could not lend 16 KB\n");
        return;
    }
    uint8_t *img = memwin_image();      // the RAM-1V mode: all 64 KB
    if (img && argc > 0 && strcmp(argv[0], "peek")) {
        printf("the DPI is RAM-1V now (DPI.INI [card.ram1v]): its memory is SAPI's; 'bus peek', 'bus poke' and "
               "tools/sapimem.py reach it\n");
        return;
    }
    if (argc > 0 && (!strcmp(argv[0], "on") || !strcmp(argv[0], "off"))) {
        dpi1_win_enable(argv[0][1] == 'n');
    } else if (argc > 1 && !strcmp(argv[0], "fill")) {
        memset(m, (int)strtoul(argv[1], NULL, 16), MEMWIN_SIZE);
    } else if (argc > 1 && !strcmp(argv[0], "load")) {
        FIL f;
        UINT br = 0;
        FRESULT fr = f_open(&f, argv[1], FA_READ);
        if (fr == FR_OK) {
            fr = f_read(&f, m, MEMWIN_SIZE, &br);
            f_close(&f);
        }
        printf("%s: %s, %u bytes at C000h\n", argv[1], FRESULT_str(fr), br);
    } else if (argc > 2 && !strcmp(argv[0], "text")) {
        uint32_t a = strtoul(argv[1], NULL, 16);
        const char *t = argv[2];
        for (uint32_t i = 0; t[i] && a + i >= MEMWIN_BASE && a + i < MEMWIN_BASE + MEMWIN_SIZE; i++) {
            m[a + i - MEMWIN_BASE] = (uint8_t)t[i];
        }
    } else if (argc > 1 && !strcmp(argv[0], "peek")) {
        uint32_t a = strtoul(argv[1], NULL, 16), n = argc > 2 ? strtoul(argv[2], NULL, 0) : 64;
        uint32_t lo = img ? 0 : MEMWIN_BASE;
        for (uint32_t i = 0; i < n && a + i >= lo && a + i < 0x10000u; i += 16) {
            printf("%04lX:", (unsigned long)(a + i));
            for (uint32_t j = i; j < i + 16 && j < n && a + j < 0x10000u; j++) {
                printf(" %02X", img ? img[a + j] : m[a + j - MEMWIN_BASE]);
            }
            printf("\n");
        }
        return;
    } else if (argc > 0) {
        printf("bus win [on|off | fill <byte> | load <file> | peek <addr> [n] | text <addr> <text>]\n");
        return;
    }
    uint32_t swaps, lost, checks;
    int st;
    dpi1_win_counts(&swaps, &lost, &checks, &st);
    sniffer_counts_t k = sniffer_counts();
    if (img) {
        uint8_t map = dpi1_ram_map();
        printf("RAM-1V emulated (DPI.INI [card.ram1v]): 64 KB, map %02X (MAP1 %s, MAP2 %s), the hole %s-FFFFh\n", map,
               (map & 0x40u) ? "H" : "L", (map & 0x80u) ? "H" : "L", (map & 0x40u) ? "C000h" : "F800h");
    } else {
        printf("memory window C000h-FFFFh (OUT 63h with MAP1 = H, MAP2 = L): %s, %s\n",
               dpi1_win_enabled() ? "on" : "off", dpi1_win_active() ? "MAPPED now (mem1)" : "not mapped (devio1)");
    }
    printf("switches %lu, lost by U6 %lu, U6 read %lu times (last %02X); the Z80 wrote %lu bytes into it\n",
           (unsigned long)swaps, (unsigned long)lost, (unsigned long)checks, st & 0xFF, (unsigned long)k.mem_w);
    printf("window accesses seen: reads %lu, writes %lu (the PIO answers the reads itself)\n",
           (unsigned long)k.mem_r, (unsigned long)k.mem_w);
    if (img) printf("resets seen (0000h with a map other than 00): %lu\n", (unsigned long)dpi1_ram_resets());
    printf("core 1 behind the ring by at most %lu words of 256 (since the last 'bus win')\n",
           (unsigned long)dpi1_ring_backlog(true));
    uint32_t gap_out, gap_in;
    dpi1_poll_gaps(&gap_out, &gap_in);
    printf("core 1 at most %lu cycles in the devio loop, %lu in a quiet poll\n", (unsigned long)gap_out,
           (unsigned long)gap_in);
    uint32_t q = dpi1_sm_state();
    printf("state machine: pc %lu, rx %lu, tx %lu, I/O pending %lu, enabled %lu, WAIT out %lu oe %lu, "
           "fdebug txstall %lX txover %lX rxstall %lX\n", (unsigned long)(q & 31), (unsigned long)(q >> 8 & 15),
           (unsigned long)(q >> 12 & 15), (unsigned long)(q >> 16 & 1), (unsigned long)(q >> 17 & 1),
           (unsigned long)(q >> 18 & 1), (unsigned long)(q >> 19 & 1), (unsigned long)(q >> 20 & 15),
           (unsigned long)(q >> 24 & 15), (unsigned long)(q >> 28 & 15));
    if (sh_detail() && dpi1_win_active()) {
        uint32_t w[32];
        dpi1_ring_last(w, 32);
        printf("the last accesses of ours (address, data words xxFF..):");
        for (int i = 0; i < 32; i++) printf("%s%04lX", i % 16 ? " " : "\n ", (unsigned long)(w[i] & 0xFFFFu));
        printf("\n");
    }
    zrd_shadow_t z = zrd_shadow();
    if (z.known63) printf("63h last written by the Z80: %02X\n", z.r63);
    else printf("63h not written by the Z80 since the DPI started\n");
}

// bus ram1v on|off: the DPI as RAM-1V (DPI.INI [card.ram1v] enable, after 'dpi restart'; docs/funkce/ram1v.md)
static void c_bus_ram1v(int argc, char **argv, char *raw) {
    UNUSED;
    bool on = argc > 0 && !strcmp(argv[0], "on");
    if (argc < 1 || (!on && strcmp(argv[0], "off"))) {
        printf("bus ram1v on|off   (now %s)\n", memwin_ram() ? "on" : "off");
        return;
    }
    if (on && !memwin_ram() && dpi_bus_sapi_running()) {
        int n;
        const char *err = sapimem_ram_card(&n);
        if (!err && n >= SAPIMEM_RAM_CARD) {
            printf("a memory answers in 0000h-BFFFh (%d of %d bytes): the card RAM-1V is in the rack. Switch SAPI off,\n"
                   "take the card out, then 'bus ram1v on' again\n", n, SAPIMEM_RAM_PROBES);
            return;
        }
        if (err) printf("(the card RAM-1V not checked: %s; the DPI checks again when SAPI runs)\n", err);
    }
    if (repo_config_set("card.ram1v", "enable", on ? "1" : "0")) {
        printf("DPI.INI could not be written\n");
        return;
    }
    sapimem_ram1v_clear();
    printf("[card.ram1v] enable=%d in DPI.INI: 'dpi restart' %s. %s\n", on ? 1 : 0,
           on ? "makes the DPI the RAM of SAPI" : "gives the memory back to the RAM disk cache",
           on ? "Only without the card RAM-1V in SAPI (both would drive the bus); the restart clears the memory, "
                "reset SAPI afterwards." : "Put the card RAM-1V back first.");
}

// bus say [text]: a message bar on the top line of the AND-1V; without text: the line as it was
// ("text" in quotes may hold '?', which the console otherwise takes for help)
static void c_bus_say(int argc, char **argv, char *raw) {
    while (*raw == ' ') raw++;
    const char *text = *raw == '"' && argc > 0 ? argv[0] : raw;
    const char *err = sapimem_say(*text ? text : NULL);
    if (err) printf("%s\n", err);
}

// memput <addr> <hex> <sum>: up to 256 bytes into the memory of SAPI, read back; OK or ERR (tools/sapimem.py)
static void c_memput(int argc, char **argv, char *raw) {
    UNUSED;
    static uint8_t buf[256];
    size_t hl = argc > 1 ? strlen(argv[1]) : 0;
    if (argc < 3 || !hl || hl % 2 || hl > 512) {
        printf("ERR usage\n");
        return;
    }
    uint8_t sum = 0;
    for (size_t i = 0; i < hl / 2; i++) {
        char h[3] = {argv[1][2 * i], argv[1][2 * i + 1], 0}, *e;
        buf[i] = (uint8_t)strtoul(h, &e, 16);
        if (*e) {
            printf("ERR hex\n");
            return;
        }
        sum += buf[i];
    }
    uint32_t a = strtoul(argv[0], NULL, 16);
    if (sum != (uint8_t)strtoul(argv[2], NULL, 16) || a + hl / 2 > 0x10000u) {
        printf("ERR checksum or address\n");
        return;
    }
    const char *err = sapimem_write((uint16_t)a, buf, (uint32_t)(hl / 2));
    if (err) printf("ERR %s\n", err);
    else printf("OK %04lX\n", (unsigned long)a);
}

// memdump <addr> <len>: "<addr> <up to 32 bytes as hex> <sum>" lines, then END (tools/sapimem.py)
static void c_memdump(int argc, char **argv, char *raw) {
    UNUSED;
    static uint8_t buf[512];
    uint32_t a = argc > 0 ? strtoul(argv[0], NULL, 16) : 0, len = argc > 1 ? strtoul(argv[1], NULL, 16) : 0;
    if (argc < 2 || a + len > 0x10000u) {
        printf("ERROR usage: memdump <addr> <len>  (hex, within 64 KB)\n");
        return;
    }
    while (len) {
        uint32_t n = len < sizeof(buf) ? len : sizeof(buf);
        const char *err = sapimem_read((uint16_t)a, buf, n);
        if (err) {
            printf("ERROR %04lX %s\n", (unsigned long)a, err);
            return;
        }
        for (uint32_t i = 0; i < n; i += 32) {
            uint32_t m = n - i < 32 ? n - i : 32;
            uint8_t sum = 0;
            printf("%04lX ", (unsigned long)(a + i));
            for (uint32_t j = 0; j < m; j++) {
                printf("%02X", buf[i + j]);
                sum += buf[i + j];
            }
            printf(" %02X\n", sum);
        }
        a += n;
        len -= n;
    }
    printf("END\n");
}

// bus trace <addr> [n] [s]: arm a trace from the next /M1 fetch at addr, waiting up to s seconds (1, at most 120);
// bus trace: show it
static void c_bus_trace(int argc, char **argv, char *raw) {
    UNUSED;
    if (argc > 0) {
        bool out = !strcmp(argv[0], "out") && argc > 1;
        int n = argc > (out ? 2 : 1) ? atoi(argv[out ? 2 : 1]) : 64;
        bool any = !strcmp(argv[0], "any"), low = !strcmp(argv[0], "low");
        uint32_t addr = out ? SNIFFER_TRACE_OUT | (strtoul(argv[1], NULL, 16) & 0xFFu)
                      : any ? SNIFFER_TRACE_ANY : low ? SNIFFER_TRACE_LOW : strtoul(argv[0], NULL, 16) & 0xFFFFu;
        int secs = argc > (out ? 3 : 2) ? atoi(argv[out ? 3 : 2]) : 1;
        if (secs < 1) secs = 1;
        if (secs > 120) secs = 120;
        sniffer_trace_arm(addr, n, (uint32_t)secs * 1000u);
        if (out) printf("armed: %d cycles around the next OUT to %02lXh ('bus trace' shows them)\n", n,
                        (unsigned long)(addr & 0xFFu));
        else if (any) printf("armed: %d cycles from the next /M1 fetch ('bus trace' shows them)\n", n);
        else if (low) printf("armed: %d cycles around the next /M1 fetch at 0008h-00FFh ('bus trace' shows them)\n",
                             n);
        else printf("armed: %d cycles from the next /M1 fetch at %04lXh ('bus trace' shows them)\n", n,
                    (unsigned long)addr);
        printf("for at most %d s the emulated ports do not answer\n", secs);
        return;
    }
    const uint32_t *w;
    int n = sniffer_trace_get(&w);
    if (n < 0) {
        printf(sniffer_mode_is_all() ? "armed, the trigger has not come yet\n"
                                     : "the trigger did not come in time (or nothing armed)\n");
        return;
    }
    int pre = sniffer_trace_pre();
    for (int i = 0; i < n; i++) {
        uint32_t c = w[i];
        const char *k = !(c & DPI1_CYC_MR) ? (!(c & DPI1_CYC_M1) ? "M1 " : "MR ") : !(c & DPI1_CYC_MW) ? "MW "
                      : !(c & DPI1_CYC_IOR) ? "IN " : "OUT";
        printf("%4d %s %04X %02X%s\n", i - pre, k, dpi_cycle_addr(c), dpi_cycle_data(c), i == pre ? "  <-" : "");
    }
}
#endif
static void c_bus_stats(int argc, char **argv, char *raw) { UNUSED; cmd_stats(); }
static void c_bus_counters(int argc, char **argv, char *raw) {
    UNUSED;
    devio_stats_t s = devio_stats();
    printf("reads answered %lu, writes handled %lu, answered by the watchdog %lu, sniffer overflows %lu; the watchdog "
           "while SAPI was off or held at power-on %lu\n", (unsigned long)s.reads, (unsigned long)s.writes,
           (unsigned long)s.recoveries, (unsigned long)s.overflows, (unsigned long)s.recoveries_off);
    uint32_t d[4];
    repo_debug(d);
    printf("core 1 loops %lu, repo busy %lu, last request %02lX, queue %lu/%lu\n", (unsigned long)s.loops,
           (unsigned long)d[0], (unsigned long)d[1], (unsigned long)d[2], (unsigned long)d[3]);
}
static void c_bus_loop(int argc, char **argv, char *raw) { UNUSED; loop_print(); }
static void c_dpi_boot(int argc, char **argv, char *raw) { UNUSED; boot_print(); }
// bus perf: accesses and collisions in the SRAM banks (the 4 BUSCTRL counters, 24 bits, saturating). A timer adds
// them up every 10 ms and clears them, so they never saturate and the main loop goes on while it counts.
static const struct {
    const char *name;
    uint8_t ev[4];
} perf_sets[] = {
    {"lo", {arbiter_sram0_perf_event_access_contested, arbiter_sram1_perf_event_access_contested,
            arbiter_sram2_perf_event_access_contested, arbiter_sram3_perf_event_access_contested}},
    {"hi", {arbiter_sram4_perf_event_access_contested, arbiter_sram5_perf_event_access_contested,
            arbiter_sram6_perf_event_access_contested, arbiter_sram7_perf_event_access_contested}},
    {"loa", {arbiter_sram0_perf_event_access, arbiter_sram1_perf_event_access, arbiter_sram2_perf_event_access,
             arbiter_sram3_perf_event_access}},
    {"hia", {arbiter_sram4_perf_event_access, arbiter_sram5_perf_event_access, arbiter_sram6_perf_event_access,
             arbiter_sram7_perf_event_access}},
    {"scr", {arbiter_sram8_perf_event_access, arbiter_sram8_perf_event_access_contested,
             arbiter_sram9_perf_event_access, arbiter_sram9_perf_event_access_contested}},
};
static repeating_timer_t perf_timer;
static volatile uint64_t perf_sum[4];
static volatile uint32_t perf_ticks, perf_left;
static int perf_set = -1;

static bool perf_tick(repeating_timer_t *t) {
    (void)t;
    for (int i = 0; i < 4; i++) {
        perf_sum[i] += busctrl_hw->counter[i].value;
        busctrl_hw->counter[i].value = 0;      // any write clears it
    }
    perf_ticks++;
    if (--perf_left) return true;
    busctrl_hw->perfctr_en = 0;
    return false;
}

// the event number as text: SRAMn and what (the enum counts down in fours from SRAM0 at 55)
static void perf_event_name(uint8_t ev, char *out, size_t n) {
    static const char *const what[] = {"stall up", "stall down", "contested", "access"};
    int bank = (55 - ev) / 4;
    snprintf(out, n, "SRAM%d %s", bank, what[ev & 3u]);
}

static void c_bus_perf(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc) {
        int set = -1;
        for (int i = 0; i < (int)(sizeof(perf_sets) / sizeof(perf_sets[0])); i++) {
            if (!strcmp(argv[0], perf_sets[i].name)) set = i;
        }
        if (set < 0) {
            printf("which counters: lo, hi (collisions in SRAM0-3, SRAM4-7), loa, hia (all accesses), scr (SRAM8, 9)\n");
            return;
        }
        uint32_t secs = argc > 1 ? strtoul(argv[1], NULL, 10) : 5u;
        if (secs < 1u || secs > 600u) secs = 5u;
        cancel_repeating_timer(&perf_timer);
        busctrl_hw->perfctr_en = 0;
        for (int i = 0; i < 4; i++) {
            busctrl_hw->counter[i].sel = perf_sets[set].ev[i];
            busctrl_hw->counter[i].value = 0;
            perf_sum[i] = 0;
        }
        perf_ticks = 0;
        perf_left = secs * 100u;
        perf_set = set;
        busctrl_hw->perfctr_en = 1;
        if (!add_repeating_timer_ms(-10, perf_tick, NULL, &perf_timer)) {
            busctrl_hw->perfctr_en = 0;
            printf("no timer free\n");
            return;
        }
        printf("counting %s for %lu s ('bus perf' shows it)\n", perf_sets[set].name, (unsigned long)secs);
        return;
    }
    if (perf_set < 0) {
        printf("nothing counted yet: bus perf lo|hi|loa|hia|scr [s]\n");
        return;
    }
    uint32_t ticks = perf_ticks;
    printf("%s, %lu.%02lu s%s\n", perf_sets[perf_set].name, (unsigned long)(ticks / 100u), (unsigned long)(ticks % 100u),
           perf_left ? " (still counting)" : "");
    for (int i = 0; i < 4; i++) {
        char name[24];
        perf_event_name(perf_sets[perf_set].ev[i], name, sizeof(name));
        uint64_t sum = perf_sum[i];
        printf("  %-18s %12llu  %10llu /s\n", name, (unsigned long long)sum,
               ticks ? (unsigned long long)(sum * 100u / ticks) : 0ull);
    }
}
static void c_bus_log(int argc, char **argv, char *raw) { (void)raw; cmd_log(argc ? argv[0] : NULL, argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL); }

// ramdisk save|load|verify|stop: the real ZRD-1V as bus master (common/zrdhw keeps its old command names)
static void zrdhw(const char *cmd, int argc, char **argv) {
    zrdhw_command(cmd, argc > 0 ? argv[0] : NULL, argc > 1 ? argv[1] : NULL, argc > 2 ? argv[2] : NULL);
}
// The emulation sits on the port of the real card (the real one is out of the rack): save, load and verify work
// with the emulated RAM disk (common/rdhex.c), else with the real card as bus master (common/zrdhw.c).
static bool real_card_free(void) {
    return !real_card_shadowed();
}
static void emulated(const char *why) {
    if (why) printf("%s\n", why);
}
static void c_ramdisk_stop(int argc, char **argv, char *raw) {
    UNUSED;
    if (rdhex_busy()) {
        rdhex_stop();
        ramdisk_show();
        return;
    }
    static char stop[] = "stop";
    char *a[] = {stop};
    zrdhw("zrdhw", 1, a);
}
static void c_ramdisk_save(int argc, char **argv, char *raw) {
    (void)raw;
    if (real_card_free()) zrdhw("zrdsave", argc, argv);
    else if (argc > 1) printf("the emulated RAM disk is saved whole: ramdisk save [file]\n");
    else emulated(rdhex_save(argc ? argv[0] : NULL));
}
static void c_ramdisk_load(int argc, char **argv, char *raw) {
    (void)raw;
    if (real_card_free()) zrdhw("zrdload", argc, argv);
    else if (argc > 1) printf("a HEX file has its addresses, a .bin goes from 000000: ramdisk load <file>\n");
    else emulated(rdhex_load(argc ? argv[0] : NULL));
}
static void c_ramdisk_verify(int argc, char **argv, char *raw) {
    (void)raw;
    if (real_card_free()) zrdhw("zrdverify", argc, argv);
    else emulated(rdhex_verify(argc ? argv[0] : NULL));
}
static void c_bus_in(int argc, char **argv, char *raw) { (void)raw; zrdhw("bmin", argc, argv); }
static void c_bus_out(int argc, char **argv, char *raw) { (void)raw; zrdhw("bmout", argc, argv); }
// the old names: zrdhw [stop], zrdsave, zrdload, zrdverify, bmin, bmout; zrddump and zrdput for tools/zrd.py
static void c_zrdhw(int argc, char **argv, char *raw) { (void)raw; zrdhw("zrdhw", argc, argv); }
static void c_zrddump(int argc, char **argv, char *raw) { (void)raw; zrdhw("zrddump", argc, argv); }
static void c_zrdput(int argc, char **argv, char *raw) { (void)raw; zrdhw("zrdput", argc, argv); }

#define U SH_USER
#define E SH_EXPERT
#define A SH_ALIAS
#define P SH_PROTOCOL

static const sh_cmd_t cmds[] = {
    {"status", NULL, "overview: SAPI, time, Wi-Fi, SD card, cards", U, c_status, NULL},
    {"cards", NULL, "the emulated cards and their state", U, c_cards, NULL},
    {"card on", "<card>", "turn an emulated card on again (enable=1, after dpi restart)", U, c_card_on, "card on dsp"},
    {"card off", "<card>", "turn an emulated card off, its keys kept (enable=0)", U, c_card_off, "card off dsp"},
    {"card list", NULL, "the cards the DPI can emulate, in DPI.INI or not", U, c_card_list, NULL},
    {"card add", "<type> [base]", "a new emulated card into DPI.INI (after dpi restart)", U, c_card_add,
     "card add DSM-1V 18"},
    {"card remove", "<card>", "a card out of DPI.INI with all its keys (DPI.BAK keeps the file)", U, c_card_remove,
     "card remove dsp"},
    {"ports", NULL, "who answers on which port (emulated, [bench])", U, c_ports, NULL},
    {"bench", NULL, "the physical cards in the rack (DPI.INI [bench])", U, c_bench, NULL},
    {"bench add", "<name> [ports] [writes]", "a physical card (no ports: CGA-1V)", U, c_bench_add,
     "bench add MPH-1V 50-57"},
    {"bench remove", "<name>", "take a physical card off the list", U, c_bench_remove, "bench remove MPH-1V"},
    {"bench check", NULL, "are the cards in the rack? (bus master reads, no side effects)", U, c_bench_check, NULL},
    {"bench test", "[card|all]", "test the cards for real (DPI-1): memory overwritten, ZRMD-1 saved and back, SAPI reset",
     U, c_bench_test, "bench test MPH-1V"},
    {"bench yes", NULL, "answer a question of 'bench test' with yes", U, c_bench_yes, NULL},
    {"bench no", NULL, "answer a question of 'bench test' with no (skips that part)", U, c_bench_no, NULL},
    {"bench stop", NULL, "stop 'bench test' (SAPI is reset when it has changed something)", U, c_bench_stop, NULL},

    {"disk", NULL, "drives of PMD32-SD and RPD-1", U, c_disk, NULL},
    {"disk list", NULL, "images in the PMD32 folder", U, c_disk_list, NULL},
    {"disk mount", "pmd|rpd|fdc <drive> <image> [wp]", "insert an image (wp = write protected)", U, c_disk_mount,
     "disk mount pmd A CPM.PMD"},
    {"disk eject", "pmd|rpd <drive>", "take the image out", U, c_disk_eject, "disk eject rpd B"},
    {"disk flush", NULL, "changed RPD-1 tracks to the SD card now", U, c_disk_flush, NULL},
    {"pmd", "[list | mount <A-D> <image> [wp] | eject <A-D>]", "= disk ... pmd", U | A, c_pmd, NULL},
    {"rpd", "[mount <A|B> <image> [wp] | eject <A|B> | flush]", "= disk ... rpd", U | A, c_rpd, NULL},

    {"tape", NULL, "DSM-1 cassette: the tape, position, protection", U, c_tape, NULL},
    {"tape load", "<file> [wp]", "insert a .DTP tape", U, c_tape_load, "tape load GAMES.DTP wp"},
    {"tape new", "<file>", "insert a new empty tape", U, c_tape_new, NULL},
    {"tape eject", NULL, "take the tape out", U, c_tape_eject, NULL},
    {"tape rewind", NULL, "back to the start", U, c_tape_rewind, NULL},
    {"tape wp", "on|off", "write protection", U, c_tape_wp, NULL},

    {"ramdisk", NULL, "RAM disk: the emulated one, the real card and its job", U, c_ramdisk, NULL},
    {"ramdisk flush", NULL, "emulated: changed blocks to the SD card now", U, c_ramdisk_flush, NULL},
    {"ramdisk evict", "lru|clean [N]", "emulated: the cache evicts unchanged blocks first (default) or LRU",
     E, c_ramdisk_evict, NULL},
    {"ramdisk save", "[file] [addr len]", "the RAM disk to the SD card (.hex Intel HEX, else raw)", U, c_ramdisk_save,
     "ramdisk save ZRMD/BACKUP.HEX"},
    {"ramdisk load", "<file> [addr]", "a file from the SD card into the RAM disk", U, c_ramdisk_load,
     "ramdisk load ZRMD/BACKUP.HEX"},
    {"ramdisk verify", "<file> [addr]", "compare the RAM disk with a file", U, c_ramdisk_verify, NULL},
    {"ramdisk stop", NULL, "stop the job running", U, c_ramdisk_stop, NULL},
    {"zrd", "[flush]", "= ramdisk", U | A, c_ramdisk, NULL},

    {"time", NULL, "system time, NTP, RTC card", U, c_time, NULL},
    {"time sync", NULL, "ask the NTP server now", U, c_time_sync, NULL},
    {"time set", "YYYY-MM-DD HH:MM[:SS]", "set the local time", U, c_time_set, "time set 2026-10-16 18:30"},
    {"time rtc", NULL, "the RTC card shows the system time again", U, c_time_rtc, NULL},

    {"wifi", NULL, "Wi-Fi: state, IP address, signal", U, c_wifi, NULL},
    {"wifi scan", NULL, "access points in range (up to 10 s)", U, c_wifi_scan, NULL},
    {"wifi connect", NULL, "connect again with the SD card settings, from the first network", U, c_wifi_connect, NULL},
    {"wifi drop", "<s>", "test: the access point gone for s seconds", E, c_wifi_drop, "wifi drop 30"},
    {"wifi add", "[name]", "add a network: those in range to choose, the password typed hidden (USB console only)", U,
     c_wifi_add, "wifi add"},
    {"wifi forget", "<name>|<key>", "remove a network from /DPI/SECRET.INI (USB console only)", U, c_wifi_forget,
     "wifi forget Chalupa"},
    {"wifi fake", "<ssid> [password]|off", "test: a network in front of those of the SD card (until the restart)", E,
     c_wifi_fake, "wifi fake NoSuchNet"},
    {"wifi watch", "[<ip>|deaf [s]]", "test of the link checks: ping <ip> every s seconds, or no group frames; "
     "nothing = as normal", E, c_wifi_watch, "wifi watch 192.168.1.250"},
    {"scan", NULL, "= wifi scan", U | A, c_wifi_scan, NULL},
    {"auto", NULL, "= wifi connect", U | A, c_wifi_connect, NULL},

    {"net", NULL, "network game (NET A0h-A9h): relay, room, frames", U, c_net, NULL},
    {"ftp", NULL, "FTP server for the SD card: sessions, transfers", U, c_ftp, NULL},
    {"net relay", "<host> [port] [ws|tcp]", "another relay (tcp: relay.py, 8766)", E, c_net_relay,
     "net relay 192.168.1.10 8766 tcp"},
    {"net get", "<host> [path]", "HTTP GET through the repository TCP", E, c_net_get, "net get example.com /"},
    {"ngame", "[relay <host> [port] [ws|tcp]]", "= net", U | A, c_ngame, NULL},
    {"tget", "<host> [path]", "= net get", E | A, c_net_get, NULL},

    {"sd", NULL, "SD card: where it is, errors, recovery", U, c_sd, NULL},
    {"sd pc", NULL, "lend the card to the PC as a USB disk", U, c_sd_pc, NULL},
    {"sd sapi", NULL, "take the card back for SAPI", U, c_sd_sapi, NULL},
    {"sd spi", "<MHz>", "SPI clock of the card", E, c_sd_spi, "sd spi 12.5"},
    {"sd reinit", NULL, "restart the card now", E, c_sd_reinit, NULL},
    {"sd test", NULL, "test: a disk error in the open files", E, c_sd_test, NULL},
    {"sd probe", NULL, "raw answers of the card (CMD0, CMD12)", E, c_sd_probe, NULL},
    {"sd stress", "[s]", "random 4 KB writes and reads (SAPI idle)", E, c_sd_stress, "sd stress 60"},
    {"sdcard", "[pc|sapi]", "= sd pc, sd sapi", U | A, c_sdcard, NULL},

    {"config", NULL, "the configuration in use", U, c_config, NULL},
    {"config file", NULL, "/DPI/DPI.INI as it is", U, c_config_file, NULL},
    {"config log", "[all]", "/DPI/LOG.TXT: its end, or all of it", U, c_config_log, NULL},

    {"sapi", NULL, "is SAPI running", U, c_sapi, NULL},
    {"sapi reset", NULL, "reset SAPI (/RTL for 100 ms)", U, c_sapi_reset, NULL},
    {"rtl", NULL, "= sapi reset", U | A, c_sapi_reset, NULL},
    {"dpi", NULL, "the DPI: firmware, up time, CPU", U, c_dpi, NULL},
    {"dpi restart", "[cold]", "restart the DPI (SAPI keeps running; cold: as at power on, SAPI reset)", U,
     c_dpi_restart, NULL},
    {"mem", NULL, "the RAM: heap, what the cards took, the RAM disk cache", U, c_mem, NULL},
    {"dpi flash", NULL, "the flash of the Pico: the firmware, operations while SAPI runs", U, c_dpi_flash, NULL},
    {"dpi flash crc", NULL, "CRC32 of the running firmware by DMA and by the CPU, with the times", E, c_dpi_flash_crc,
     NULL},
    {"dpi flash test", "[sectors]", "erase, program and check a test area (3.5 MB) while SAPI runs", E,
     c_dpi_flash_test, "dpi flash test 16"},
    {"dpi update", "[file.uf2 [hold] | stop]", "a new firmware from the SD card (/DPI/UPDATE/), then a restart into it", U,
     c_dpi_update, "dpi update SAPI_DPI-1_v0.5.4.uf2"},

    {"repo", "<cmd> [hex | \"text\" ...]", "a command as from the Z80: status, output", E, c_repo,
     "repo 42 \"/DPI\""},
    {"repo dir", "[path]", "READDIR, records decoded", E, c_repo_dir, NULL},
    {"repo list", "[path]", "FILELIST, text records", E, c_repo_list, NULL},
    {"repo get", "<path>", "read a file through the protocol", E, c_repo_get, NULL},
    {"repo put", "<path> <text>", "write a file (create always)", E, c_repo_put, "repo put /T.TXT hello"},
    {"repo big", "<path> [kb]", "write, read back, SEEK/TELL/SIZE/TRUNC", E, c_repo_big, "repo big /BIG.BIN 64"},
    {"repo in", "0|1 [n]", "raw reads: 0 status, 1 data port", E, c_repo_in, NULL},
    {"repo out", "0|1 <hex>", "raw write: 0 command, 1 data port", E, c_repo_out, NULL},
    {"repo fixture", NULL, "create /DPITEST with test names", E, c_repo_fixture, NULL},
    {"rdir", "[path]", "= repo dir", E | A, c_repo_dir, NULL},
    {"rlist", "[path]", "= repo list", E | A, c_repo_list, NULL},
    {"rget", "<path>", "= repo get", E | A, c_repo_get, NULL},
    {"rput", "<path> <text>", "= repo put", E | A, c_repo_put, NULL},
    {"rbig", "<path> [kb]", "= repo big", E | A, c_repo_big, NULL},
    {"rin", "0|1 [n]", "= repo in", E | A, c_repo_in, NULL},
    {"rout", "0|1 <hex>", "= repo out", E | A, c_repo_out, NULL},
    {"fixture", NULL, "= repo fixture", E | A, c_repo_fixture, NULL},

    {"bus pins", NULL, "the bus pins now", E, c_bus_pins, NULL},
#if defined(DPI_BOARD_DPI1)
    {"bus monitor", "", "the monitor of SAPI: bad samples not believed, and the believed ones (reads only)", E,
     c_bus_monitor, "bus monitor"},
#endif
    {"bus led", "on|off|auto", "the LED of the card (DPI-1: D3, needs +5 V); auto: as [bus] led says", E, c_bus_led,
     "bus led on"},
    {"bus btn", "short|long", "as the button SW2: short = the IP address on the screen, long = the SD card to the PC "
     "and back", E, c_bus_btn, "bus btn short"},
    {"bus nmi", NULL, "a pulse on /INT1: NMI, the Z80 jumps to 0066h (DPI-1)", E, c_bus_nmi, NULL},
    {"bus int0", "[n] [vector]", "n interrupts on /INT0, each until /INTA (DPI-1; IM 1, with a vector IM 2)", E, c_bus_int0,
     "bus int0 100"},
    {"bus holdtest", "[n] [us]", "experiment: WAIT held us, /HOLD low, WAIT released: the time to /HLDA (plan 9f)", E,
     c_bus_holdtest, "bus holdtest 100 20"},
#if defined(DPI_BOARD_DPI1)
    {"bus cycles", "[all]", "cycles per second by kind (all: memory too)", E, c_bus_cycles, "bus cycles all"},
    {"bus trace", "[addr|any|low [n [s]]]", "cycles from the next /M1 fetch at addr (wait s seconds, 1-120)", E,
     c_bus_trace, "bus trace 0030 256 60"},
    {"bus peek", "<addr> [n]", "the memory of SAPI as bus master (hex)", E, c_bus_peek, "bus peek 0100 32"},
    {"bus dump", "<addr> [n] [map]", "the memory of SAPI, hex and ASCII, up to 4 KB (map C0: CGA-1V)", E, c_bus_dump,
     "bus dump F800 128"},
    {"debug", "[stop|go|step|over|to <addr>|set <reg> <hex>|break <addr> [if <cond>] [every <n>]|clear <addr>|all]",
     "stop the program of SAPI by NMI, its registers, change, go on; breakpoints (a condition, every n-th), steps, "
     "over a CALL or a loop, on to an address (DPI-1)", E, c_debug, "debug break 0100 if A=03"},
    {"bus poke", "<addr> <byte ...>", "write the memory of SAPI as bus master", E, c_bus_poke, "bus poke 8000 55 AA"},
    {"bus load", "<file> [addr]", "a file from the SD card into the memory of SAPI (.HEX or binary)", E, c_bus_load,
     "bus load /DPITEST/PROG.HEX"},
    {"bus go", "<addr>", "start a program in the memory of SAPI by NMI", E, c_bus_go, "bus go 8000"},
    {"bus run", "<file.COM>|- [args]", "a CP/M program from the SD card (-: at 0100h already), started by NMI", E,
     c_bus_run, "bus run /DPITEST/DPI.COM INFO"},
    {"bus map", "<b7b6> peek|poke|fill ...", "the memory with MAP1/MAP2 switched for a moment (63h)", E, c_bus_map,
     "bus map C0 peek FFC0 64"},
    {"bus win", "[on|off|fill|load|peek|text]", "the memory window C000h of the DPI (OUT 63h,40h)", E, c_bus_win,
     "bus win on"},
    {"bus ram1v", "on|off", "the DPI as the card RAM-1V (64 KB, after 'dpi restart'; the card must be out)", E,
     c_bus_ram1v, "bus ram1v on"},
    {"bus say", "[text]", "a message on the top line of the AND-1V; empty: the line back", E, c_bus_say,
     "bus say Hotovo, můžeš"},
    {"memput", "<addr> <hex> <sum>", "tools/sapimem.py: a piece into the memory of SAPI", P, c_memput, NULL},
    {"memdump", "<addr> <len>", "tools/sapimem.py: the memory of SAPI as hex lines", P, c_memdump, NULL},
#endif
    {"bus stats", NULL, "reads and writes per port during 1 s", E, c_bus_stats, NULL},
    {"bus counters", NULL, "framework counters (core 1, watchdog)", E, c_bus_counters, NULL},
    {"bus loop", NULL, "the longest parts of the main loop", E, c_bus_loop, NULL},
    {"dpi boot", NULL, "the start of the firmware step by step (us since the reset of the Pico)", E, c_dpi_boot,
     NULL},
    {"bus perf", "[lo|hi|loa|hia|scr [s]]", "accesses and collisions in the SRAM banks (BUSCTRL counters)", E,
     c_bus_perf, "bus perf hi 5"},
    {"bus log", "[clear | port <hex> [in]]", "what the Z80 wrote to port BFh (or another; in: read)", E, c_bus_log, NULL},
    {"bus in", "<port> [charge]", "one bus master read (hex; charge: D0-D7 charged to it first)", E, c_bus_in, "bus in 60"},
    {"bus out", "<port> <value>", "one bus master write (hex)", E, c_bus_out, "bus out 61 00"},
    {"pins", NULL, "= bus pins", E | A, c_bus_pins, NULL},
    {"stats", NULL, "= bus stats", E | A, c_bus_stats, NULL},
    {"loop", NULL, "= bus loop", E | A, c_bus_loop, NULL},
    {"log", "[clear]", "= bus log", E | A, c_bus_log, NULL},

    {"bm", NULL, "= ramdisk", U | A, c_ramdisk, NULL},
    {"bm stop", NULL, "= ramdisk stop", U | A, c_ramdisk_stop, NULL},
    {"bm save", "[file] [addr len]", "= ramdisk save", U | A, c_ramdisk_save, NULL},
    {"bm load", "<file> [addr]", "= ramdisk load", U | A, c_ramdisk_load, NULL},
    {"bm verify", "<file> [addr]", "= ramdisk verify", U | A, c_ramdisk_verify, NULL},
    {"bm in", "<port>", "= bus in", E | A, c_bus_in, NULL},
    {"bm out", "<port> <value>", "= bus out", E | A, c_bus_out, NULL},
    {"zrdhw", "[stop]", "= ramdisk, ramdisk stop", U | A, c_zrdhw, NULL},
    {"zrdsave", "[file] [addr len]", "= ramdisk save", U | A, c_ramdisk_save, NULL},
    {"zrdload", "<file> [addr]", "= ramdisk load", U | A, c_ramdisk_load, NULL},
    {"zrdverify", "<file> [addr]", "= ramdisk verify", U | A, c_ramdisk_verify, NULL},
    {"bmin", "<port>", "= bus in", E | A, c_bus_in, NULL},
    {"bmout", "<port> <value>", "= bus out", E | A, c_bus_out, NULL},
    {"zrddump", "<addr> <len>", "tools/zrd.py: RAM disk as hex lines", P, c_zrddump, NULL},
    {"dpi keep", NULL, "tools/load.py: changes and the state of the cards to the SD card", P, c_dpi_keep, NULL},
    {"zrdput", "<addr> <hex> <sum>", "tools/zrd.py: a piece into the RAM disk", P, c_zrdput, NULL},

    {"usb", NULL, "USB: the two COM ports, the SD card as a USB disk", U, c_usb, NULL},
    {"lines", NULL, "who is on each serial line (USB, telnet), DCD", U, c_lines, NULL},
    {"lines set", "<port> baud <n> | charset utf-8|binary | xmodem on|off",
     "an emulated DSM-1 or DSP-1 line at once, saved in DPI.INI (DSP-1: 9600 ... 200 Bd)", U, c_lines_set,
     "lines set 10 charset binary"},
    {"printer", "[on [port] | off]", "printer LST: jobs into /PRINT, listened on JPR port 03h", U, c_printer,
     "printer on 03"},
    {"usb reconnect", NULL, "a new enumeration (both COM ports blink)", E, c_usb_reconnect, NULL},
};

static const sh_group_t groups[] = {
    {"status", "overview: SAPI, time, Wi-Fi, SD card, cards"},
    {"cards", "the emulated cards and their state"},
    {"ports", "who answers on which port"},
    {"bench", "the physical cards in the rack: list, add, remove"},
    {"disk", "floppy drives: PMD32-SD, RPD-1 (images on the SD card)"},
    {"tape", "DSM-1 cassette (.DTP)"},
    {"ramdisk", "RAM disk: emulated (image on the SD card), the real card: backup"},
    {"time", "system time, NTP, RTC card"},
    {"wifi", "Wi-Fi state, access points"},
    {"net", "network game NET: relay, room"},
    {"ftp", "FTP server for the SD card"},
    {"sd", "SD card: errors, lend it to the PC"},
    {"config", "configuration: DPI.INI, LOG.TXT"},
    {"sapi", "SAPI: running, reset"},
    {"dpi", "the DPI: firmware, up time, restart"},
    {"usb", "USB: the two COM ports, the SD card as a USB disk"},
    {"lines", "who is on each serial line (USB, telnet), DCD"},
    {"printer", "printer LST: print jobs into files, live to the PC"},
    {"repo", "Repository API as from the Z80, tests"},
    {"bus", "bus pins, port counters, BFh log, bus master cycles"},
};

void commands_init(bool sd_ok) {
    sd_mounted = sd_ok;
    char v[8];
    if (config_get("console", "color", v, sizeof(v))) {
        shell_set_color_default(!(v[0] == '0' || sh_is(v, "off") || sh_is(v, "no")));
    }
    shell_init(cmds, sizeof(cmds) / sizeof(cmds[0]), groups, sizeof(groups) / sizeof(groups[0]), banner);
}
