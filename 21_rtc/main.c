// DPI firmware, step 21: the RTC 72421 of the ZRMD-1 (common/rtc72421) on 70h-7Fh, [card.rtc] in /DPI/DPI.INI.
// Its time is the system time of the DPI (common/systime): from NTP (common/ntp) with the time zone of [time];
// the Unicard GETTIME and the file times on the SD card use it too.
//
// Time:
//   time                 system time, its source, NTP; the RTC card
//   time set YYYY-MM-DD HH:MM:SS     local time (until NTP sets it)
//   time sync            ask the NTP server now
//   time rtc             the RTC card back to the system time (after a program set it)
//
// Step 20: ZRD-1V / ZRMD-1 RAM disk (common/ramdisk): a 4 MB image on the SD card behind a cache of
// 4 KB blocks with read-ahead; [card.zrd] in /DPI/DPI.INI (on the bench at 68h, the real ZRD-1V is on 60h).
//
// RAM disk:
//   zrd [flush]          cache, misses (how long the Z80 waited), loads, write-backs; flush: changes to the card
//
// Step 19: DSM-1 / DSM-1V serial card (common/dsm1), its line on the second USB serial port of the
// DPI (DCD active while a terminal has that port open). [card.dsm] in /DPI/DPI.INI; on the bench 18h/1Ch, as the
// real DSM-1V is on 10h/14h.
//
// Step 18: IDE-1 with an IDE disk (common/ide1, ide_disk) next to the DPP-1 (common/cards)
//
// With [card.ide] type=IDE-1 in /DPI/DPI.INI the DPI answers on 58h-5Fh as an IDE-1 card: an IDE disk on 58h-5Bh
// (image /IDE/SAPI_HDD.IMG, created with 128 MB if missing) gives the BIOS ECBIHD drives B: and C:; the second
// 8255 on 5Ch-5Fh takes the PMD32-SD with pmd=1 (ECMON IDE-1 variant). The PMD32-SD settings are in [pmd32].
//
// Cards:
//   cards                all emulated cards, 8255 state, IDE disk, PMD32-SD
//
// Step 17: the first emulated SAPI card, DPP-1 with a PMD32-SD (common/dpp1, pmd32, i8255)
//
// With [card.pmd] type=DPP-1 in /DPI/DPI.INI the DPI answers on 28h-2Fh as a DPP-1 card with a PMD32-SD floppy
// emulator on channel 2 (2Ch-2Fh): ECMON and the CP/M BIOS see drives D: and E: (images in /PMD32 on the SD card).
//
// PMD32-SD:
//   pmd                  card, 8255 state, drives, counters
//   pmd list             images in the PMD32 folder
//   pmd mount <A-D> <image> [wp], pmd eject <A-D>    (kept in DPI.INI)
//
// Step 16: the SD card as a USB disk for the PC (common/usb)
//
// The USB device has the console (CDC), the reset interface (picotool) and a disk (MSC). 'sdcard pc' or SDCARD B0h 01
// from the Z80 (DPI SDCARD PC) lends the SD card to the PC; Eject in Windows, unplugging USB, 'sdcard sapi' or
// SDCARD B0h 00 gives it back. Meanwhile the Repository API answers file commands with errors.
//
// USB disk:
//   sdcard [pc|sapi]     where the SD card is; to the PC as a USB disk / back for SAPI (repository command B0h)
//
// Step 15: configuration on the SD card (common/config, docs/konfigurace.md)
//
// Everything of step 14 (Repository API, Wi-Fi, TCP/DNS 80h-89h, NET A0h-A9h). At start /DPI/DPI.INI is read
// (created with the defaults if missing): [repo] enable and port, [net] relay, transport and tcp_default, [bus] dram.
// The old /DPI.INI of step 12 is moved to /DPI/SECRET.INI (Wi-Fi password). Problems go to /DPI/LOG.TXT.
//
// Configuration:
//   config [file|log]    the values in use and whether SECRET.INI is there; the DPI.INI file; /DPI/LOG.TXT
//
// Network commands:
//   wifi                 state, SSID, IP address, RSSI, the next attempt to connect
//   wifi drop <s>        test: leave the access point, it "is gone" for s seconds (the DPI connects again by itself)
//   ngame                NET (A0h-A9h, step 14c): relay, link, room; 'repo a1 ...' waits for CREATE/JOIN
//   ngame relay <host> [port] [ws|tcp]   another relay (default api.mzpico.com 80 ws; tcp: relay.py, 8766)
//   scan                 access points in range (core 0 is busy up to 10 s: the Z80 may wait meanwhile)
//   auto                 connect again with the SD card settings
//
// Console (UTF-8 typed here is converted to KOI-8cs2, as if a SAPI program sent it):
//   repo <cmd> [p ...]   command, parameters (hex bytes or "text"), 4 status bytes, output
//   rdir [path]          READDIR: every 55-byte record decoded
//   rlist [path]         FILELIST: the text records
//   rin 0|1 [n], rout 0|1 <hex>
//   fixture              creates /DPITEST with names for the tests (Czech, other letters, emoji, a long one)
//   log [clear], status, stats, pins, rtl

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "sd_card.h"
#include "dpi_bus.h"
#include "console.h"
#include "devio.h"
#include "repo.h"
#include "repo_fs.h"
#include "koi8.h"
#include "wifi.h"
#include "netgame.h"
#include "net.h"
#include "config.h"
#include "usb.h"
#include "cards.h"
#include "dsm1.h"
#include "ramdisk.h"
#include "systime.h"
#include "ntp.h"
#include "rtc72421.h"

#define LOG_PORT 0xBF
#define LOG_SIZE 4096u

// ---- cycle hook (core 1): per-port statistics and the BFh log ----

static volatile uint32_t port_r[256], port_w[256];
static volatile uint8_t log_buf[LOG_SIZE];
static volatile uint32_t log_n;

static void __not_in_flash_func(on_cycle)(uint32_t pins) {
    uint8_t port = (uint8_t)(pins >> DPI_PIN_A0);
    if (!((pins >> DPI_PIN_IOR) & 1u)) {
        port_r[port]++;
    } else {
        port_w[port]++;
        if (port == LOG_PORT && log_n < LOG_SIZE) {
            log_buf[log_n++] = (uint8_t)(pins >> DPI_PIN_D0);
        }
    }
}

// ---- SD card ----

static bool sd_mount(void) {
    if (!sd_init_driver()) {
        printf("sd_init_driver failed\n");
        return false;
    }
    sd_card_t *card = sd_get_by_num(0);
    FRESULT fr = f_mount(&card->state.fatfs, "0:", 1);
    if (fr != FR_OK) {
        printf("f_mount: %s (%d)\n", FRESULT_str(fr), fr);
        return false;
    }
    f_chdir("0:/");
    return true;
}

// ---- console (core 0) ----

static void print_help(void) {
    printf("\nDPI step 21: RTC, RAM disk, DSM-1, IDE-1, DPP-1 with PMD32-SD, Repository API on %02Xh/%02Xh, Wi-Fi\n",
           dpi_config.repo_port, dpi_config.repo_port + 1);
    printf("  cards               emulated cards: DPP-1, IDE-1 (disk), PMD32-SD, DSM-1, RAM disk, RTC\n");
    printf("  time [sync]         system time (NTP), RTC card; time set YYYY-MM-DD HH:MM[:SS]\n");
    printf("  zrd [flush]        RAM disk: cache, misses, Z80 wait; flush changes to the SD card\n");
    printf("  loop                the longest time of each part of the main loop since the last 'loop'\n");
    printf("  tape [load <f> [wp] | new <f> | eject | rewind | wp on|off]  DSM-1 cassette (.DTP)\n");
    printf("  pmd [list]          PMD32-SD: state, drives; images in the PMD32 folder\n");
    printf("  pmd mount <A-D> <image> [wp], pmd eject <A-D>\n");
    printf("  sdcard [pc|sapi]    SD card: where it is; to the PC as a USB disk; back for SAPI\n");
    printf("  config [file|log]   configuration in use, /DPI/DPI.INI as it is, /DPI/LOG.TXT\n");
    printf("  wifi, scan, auto    Wi-Fi state, access points, connect again\n");
    printf("  wifi drop <s>       test: access point gone for s seconds (reconnects by itself)\n");
    printf("  repo <cmd> [p ...]  command, parameters (hex bytes or \"text\"), status, output\n");
    printf("  rdir [path]         READDIR, records decoded\n");
    printf("  rlist [path]        FILELIST, text records\n");
    printf("  rin 0|1 [n]         raw reads: 0 = status port, 1 = data port\n");
    printf("  rout 0|1 <hex>      raw write: 0 = command port, 1 = data port\n");
    printf("  rget <path>         read a file through the protocol\n");
    printf("  rput <path> <text>  write a file (create always)\n");
    printf("  rbig <path> [kb]    write kb KB, read back, SEEK/TELL/SIZE/TRUNC test (default 64)\n");
    printf("  fixture             create /DPITEST with test names\n");
    printf("  log [clear]         what the Z80 wrote to %02Xh\n", LOG_PORT);
    printf("  status, stats       framework counters, reads and writes per port during one second\n");
    printf("  ngame               NET state (relay, room, frames)\n");
    printf("  ngame relay <host> [port] [ws|tcp]  another relay (tcp = JSON lines, relay.py 8766)\n");
    printf("  pins, rtl           bus pins, reset SAPI over /RTL\n");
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
        printf("usage: repo <cmd> [hex bytes or \"text\" ...]\n");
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
        sleep_ms(10);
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
    // /DPI with DPI.INI and SECRET.INI: made by config_load at start (step 13d wrote placeholders here)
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
        printf("usage: tget <host> [path]\n");
        return;
    }
    absolute_time_t t0 = get_absolute_time();
    repo_out(0, 0x88);                              // DNSREQ
    send_text(host);
    do {
        repo_out_bytes(0x89, b, sizeof(b));         // DNSRES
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
    } while (b[1] == 1 && absolute_time_diff_us(t0, get_absolute_time()) < 10000000);
    printf("TCPSTATUS %02X %02X (connected %u, state %u) after %lld ms\n", b[0], b[1], b[0], b[1],
           (long long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    if (b[0] != 1) return;
    char req[200];
    int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: DPI-1L\r\n\r\n",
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
        sleep_ms(5);
    }
    printf("\n... %lu bytes received in %lld ms\n", (unsigned long)total,
           (long long)(absolute_time_diff_us(t0, get_absolute_time()) / 1000));
    repo_out(0, 0x84);                              // TCPCLOSE
}

static void cmd_log(const char *a1) {
    if (a1 && strcmp(a1, "clear") == 0) {
        log_n = 0;
        printf("log cleared\n");
        return;
    }
    uint32_t n = log_n;
    printf("%lu bytes written to %02Xh:\n", (unsigned long)n, LOG_PORT);
    for (uint32_t i = 0; i < n; i += 16) {
        uint32_t k = n - i < 16 ? n - i : 16;
        uint8_t b[16];
        for (uint32_t j = 0; j < k; j++) b[j] = log_buf[i + j];
        printf("  %03lX:", (unsigned long)i);
        print_bytes(b, k);
    }
}

static void cmd_stats(void) {
    memset((void *)port_r, 0, sizeof(port_r));
    memset((void *)port_w, 0, sizeof(port_w));
    absolute_time_t end = make_timeout_time_ms(1000);
    while (!time_reached(end)) {
        repo_service();                 // core 0 must keep serving the Z80 meanwhile
        devio_watchdog();
    }
    printf("port   reads/s  writes/s\n");
    for (int p = 0; p < 256; p++) {
        if (port_r[p] || port_w[p]) {
            printf("  %02X  %8lu  %8lu\n", p, (unsigned long)port_r[p], (unsigned long)port_w[p]);
        }
    }
}

static void rtl_pulse(void) {
    gpio_set_dir(DPI_PIN_RTL, GPIO_OUT);    // /RTL is open-drain: output 0 = pulled low
    sleep_ms(100);
    gpio_set_dir(DPI_PIN_RTL, GPIO_IN);
}

// the longest time of each part of the main loop (console 'loop'): whatever runs long here delays the emulated
// cards (a RAM disk block the Z80 waits for is loaded only when the loop gets to it)
static const char *const loop_names[] = {"repo", "wifi", "netgame", "usb", "cards", "other", "console"};
static uint32_t loop_max[7];

static uint32_t loop_mark(int i, uint32_t t) {
    uint32_t now = time_us_32();
    if (now - t > loop_max[i]) loop_max[i] = now - t;
    return now;
}

static void cmd_loop(void) {
    for (int i = 0; i < 7; i++) {
        printf("  %-8s %7lu us\n", loop_names[i], (unsigned long)loop_max[i]);
        loop_max[i] = 0;
    }
}

// time [set YYYY-MM-DD HH:MM:SS | sync | rtc]
static void cmd_time(char *a1, char *a2, char *rest) {
    if (a1 && strcmp(a1, "rtc") == 0) {
        rtc72421_follow_system();
    } else if (a1 && strcmp(a1, "sync") == 0) {
        ntp_sync();
        printf("NTP: asking (the answer within about 5 s)\n");
    } else if (a1 && strcmp(a1, "set") == 0) {
        char *t = strtok_r(NULL, " ", &rest);
        int y, mo, d, h = 0, mi = 0, s = 0;
        if (!a2 || sscanf(a2, "%d-%d-%d", &y, &mo, &d) != 3 || (t && sscanf(t, "%d:%d:%d", &h, &mi, &s) < 2) ||
            y < 1980 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 59) {
            printf("usage: time set YYYY-MM-DD HH:MM[:SS]  (local time)\n");
            return;
        }
        systime_set_local((uint32_t)systime_days_from_civil(y, mo, d) * 86400u + (uint32_t)(h * 3600 + mi * 60 + s),
                          0, SYSTIME_CONSOLE);
    }
    systime_print();
    ntp_print();
    rtc72421_print();
}

static void execute(char *line) {
    char *rest = NULL;
    char *cmd = strtok_r(line, " ", &rest);
    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "repo") == 0) {
        cmd_repo(rest);
        return;
    } else if (strcmp(cmd, "rput") == 0) {         // rput <path-without-spaces> <text...>
        char *path = strtok_r(NULL, " ", &rest);
        cmd_rput(path, rest);
        return;
    } else if (strcmp(cmd, "rdir") == 0 || strcmp(cmd, "rlist") == 0) {
        while (rest && *rest == ' ') rest++;
        cmd_dir(strcmp(cmd, "rdir") == 0 ? 0x41 : 0x42, rest && *rest ? rest : NULL);
        return;
    }
    char *a1 = strtok_r(NULL, " ", &rest);
    char *a2 = strtok_r(NULL, " ", &rest);
    if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "rin") == 0) {
        uint8_t off = a1 ? (uint8_t)strtoul(a1, NULL, 10) : 0;
        uint32_t n = a2 ? (uint32_t)strtoul(a2, NULL, 10) : 1;
        uint8_t b[64];
        if (n > sizeof(b)) n = sizeof(b);
        for (uint32_t i = 0; i < n; i++) b[i] = repo_in(off ? 1 : 0);
        print_bytes(b, n);
    } else if (strcmp(cmd, "rout") == 0) {
        if (!a1 || !a2) {
            printf("usage: rout 0|1 <hex>\n");
            return;
        }
        repo_out(strtoul(a1, NULL, 10) ? 1 : 0, (uint8_t)strtoul(a2, NULL, 16));
    } else if (strcmp(cmd, "rget") == 0) {
        cmd_rget(a1);
    } else if (strcmp(cmd, "rbig") == 0) {
        cmd_rbig(a1, a2 ? (uint32_t)strtoul(a2, NULL, 10) : 64);
    } else if (strcmp(cmd, "fixture") == 0) {
        cmd_fixture();
    } else if (strcmp(cmd, "log") == 0) {
        cmd_log(a1);
    } else if (strcmp(cmd, "status") == 0) {
        devio_stats_t s = devio_stats();
        printf("reads answered %lu, writes handled %lu, answered by the watchdog %lu, sniffer overflows %lu\n",
               (unsigned long)s.reads, (unsigned long)s.writes, (unsigned long)s.recoveries,
               (unsigned long)s.overflows);
        uint32_t d[4];
        repo_debug(d);
        printf("core 1 loops %lu, repo busy %lu, last request %02lX, queue %lu/%lu\n", (unsigned long)s.loops,
               (unsigned long)d[0], (unsigned long)d[1], (unsigned long)d[2], (unsigned long)d[3]);
    } else if (strcmp(cmd, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(cmd, "tget") == 0) {
        cmd_tget(a1, a2);
    } else if (strcmp(cmd, "loop") == 0) {
        cmd_loop();
    } else if (strcmp(cmd, "time") == 0) {
        cmd_time(a1, a2, rest);
    } else if (strcmp(cmd, "zrd") == 0) {
        if (a1 && strcmp(a1, "flush") == 0) ramdisk_flush();
        ramdisk_print();
    } else if (strcmp(cmd, "tape") == 0) {
        static char targs[96];
        snprintf(targs, sizeof(targs), "%s%s%s%s%s", a1 ? a1 : "", a2 ? " " : "", a2 ? a2 : "",
                 rest && *rest ? " " : "", rest && *rest ? rest : "");
        dsm1_tape_command(targs[0] ? targs : NULL);
    } else if (strcmp(cmd, "cards") == 0) {
        cards_print();
    } else if (strcmp(cmd, "pmd") == 0) {
        static char args[96];
        snprintf(args, sizeof(args), "%s%s%s%s%s", a1 ? a1 : "", a2 ? " " : "", a2 ? a2 : "",
                 rest && *rest ? " " : "", rest && *rest ? rest : "");
        cards_pmd_command(args[0] ? args : NULL);
    } else if (strcmp(cmd, "sdcard") == 0) {
        if (a1 && (strcmp(a1, "pc") == 0 || strcmp(a1, "sapi") == 0)) {
            // through the repository, as DPI.COM does: its file and directory are closed first
            uint8_t s[4];
            repo_out(0, 0xB0);
            repo_out(1, a1[0] == 'p' ? 1 : 0);
            read_status(s);
            if (s[0] & REPO_ST_ERROR) {
                printf("SDCARD: error %u%s\n", s[2], s[2] == REPO_ERR_BUSY ? " (no PC on the USB)" : "");
            } else if (s[0] & REPO_ST_DOUTRQ) {
                repo_in(1);
            }
        }
        usb_print();
    } else if (strcmp(cmd, "config") == 0) {
        if (a1 && (strcmp(a1, "log") == 0 || strcmp(a1, "file") == 0)) config_print_file(a1[0] == 'l');
        else config_print();
    } else if (strcmp(cmd, "ngame") == 0) {
        if (a1 && strcmp(a1, "relay") == 0 && a2) {    // ngame relay <host> [port] [ws|tcp]
            char *port = strtok_r(NULL, " ", &rest), *mode = strtok_r(NULL, " ", &rest);
            bool ws = !mode || strcmp(mode, "tcp") != 0;
            netgame_config(a2, port ? (uint16_t)strtoul(port, NULL, 10) : (ws ? 80 : 8766), ws);
        }
        netgame_print();
    } else if (strcmp(cmd, "wifi") == 0) {
        if (a1 && strcmp(a1, "drop") == 0) wifi_drop(a2 ? (uint32_t)strtoul(a2, NULL, 10) : 0);
        wifi_print_status();
    } else if (strcmp(cmd, "scan") == 0) {
        wifi_scan();
    } else if (strcmp(cmd, "auto") == 0) {
        printf("%s\n", wifi_auto() ? "connecting in the background" : "no [wifi] ssid/password on the SD card");
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
        printf("SAPI running: %s\n", dpi_bus_sapi_running() ? "yes" : "no");
    } else if (strcmp(cmd, "rtl") == 0) {
        if (!dpi_bus_sapi_running()) {
            printf("SAPI is not running, nothing to do\n");
            return;
        }
        rtl_pulse();
        printf("SAPI reset\n");
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    dpi_bus_init_passive();         // bus pins first: inputs, no pulls
    dpi_clock_init(DPI_SYS_KHZ_DEFAULT);   // 250 MHz: core 1 answers within one wait state (before the SD card)
    dpi_bus_monitor_start();
    stdio_init_all();

    bool sd = sd_mount();           // core 0 owns FatFs from now on
    config_load(sd);                // /DPI/DPI.INI into dpi_config (defaults without the SD card)
    systime_init();                 // the AON timer and the time zone of [time], before the Repository API
    netgame_config(dpi_config.relay_host, dpi_config.relay_port, dpi_config.relay_ws);
    net_set_default(dpi_config.tcp_ip, dpi_config.tcp_port);
    wifi_init();                    // CYW43 takes its PIO state machine before devio looks for a free PIO block
    devio_init();
    devio_set_cycle_hook(on_cycle);
    if (dpi_config.repo_enable) {
        repo_init(dpi_config.repo_port);    // Repository API, B0h/B1h by default
    }
    cards_init();                   // emulated cards configured in DPI.INI (DPP-1, IDE-1, PMD32-SD)
    devio_start();                  // core 1
    if (sd) {
        wifi_auto();                // connect in the background with the SD card settings
    }

    while (true) {
        uint32_t t = time_us_32();
        repo_service();             // SD card work of the Repository API
        t = loop_mark(0, t);
        wifi_poll();                // Wi-Fi state, retry after a failed connection
        ntp_poll();                 // NTP once Wi-Fi is up, then every hour
        t = loop_mark(1, t);
        netgame_poll();             // NET: ends a pending CREATE/JOIN, 10 s timeout
        t = loop_mark(2, t);
        usb_poll();                 // USB disk: the card comes back after Eject or when USB is unplugged
        t = loop_mark(3, t);
        cards_poll();               // PMD32-SD protocol (timeouts in ms), IDE sectors, RAM disk
        t = loop_mark(4, t);
        static bool was_running;
        bool running = dpi_bus_sapi_running();
        if (was_running && !running) {
            netgame_reset();        // SAPI reset or switched off: leave the NET room (no player is left in it)
            cards_reset();          // /RES resets the 8255 of the cards
        }
        was_running = running;
        if (devio_watchdog()) {
            printf("\n[devio] core 1 did not answer for 50 ms: the watchdog answered FFh\n");
        }
        if (repo_take_boot_request() && dpi_bus_sapi_running()) {
            printf("\n[repo] BOOT: resetting SAPI\n");
            rtl_pulse();
        }
        t = loop_mark(5, t);
        console_poll(print_help, execute);
        loop_mark(6, t);
        static bool told;
        if (!told && !sd) {
            told = true;
            printf("\n[repo] no SD card: file commands will fail\n");
        }
    }
}
