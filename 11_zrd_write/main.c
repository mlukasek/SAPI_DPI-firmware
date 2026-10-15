// DPI firmware, step 11: writing the ZRD-1V RAM disk as bus master, from the SD card and from the PC
//
// What to try here:
//  - common/zrd.c: zrd_write() shares one bus master session with zrd_read() (checks, page handling, restore)
//  - every write is verified by reading it back
//  - a simple line protocol for the PC: 'zrdput' carries 256 bytes as hex with a checksum, answers OK or ERR
//
// Commands (type into the terminal, finish with Enter), besides those of step 10:
//   zrdtest [addr]             one page: read, write a pattern, verify, write the original back, verify
//   zrdload <file> [kb]        write a 4 MB image from the SD card into the RAM disk, verify every burst
//   zrdput <addr> <hex> <sum>  write up to 256 bytes (for tools/zrd.py), verify, answer OK or ERR
//   echo on|off                console echo (tools/zrd.py switches it off)
//   zrdstate, zrdread, zrdbackup, zrdcmp, zrddump, sd, ls, pins, stats, rtl   as in step 10

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "sd_card.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "console.h"
#include "bm.h"
#include "zrd.h"

#define BURST_MAX 16384
#define IDLE_MS   20            // the Z80 must not have touched the RAM disk for this long

static uint8_t burst[BURST_MAX];
static bool mounted;

// ---- interrupt sniffer: RAM disk tracker + per port counters for 'stats' ----

static volatile uint32_t port_r[256], port_w[256];

static void __not_in_flash_func(on_cycle)(const io_cycle_t *c) {
    zrd_track(c);
    if (c->kind == 'R') port_r[c->addr]++; else port_w[c->addr]++;
}

static void print_help(void) {
    printf("\nDPI step 11: ZRD-1V write (JP1/JP2 in BM)\n");
    printf("  zrdtest [addr]           page test: pattern, verify, original back (default 3FFF00)\n");
    printf("  zrdload <file> [kb]      4 MB image from the SD card into the RAM disk, verified\n");
    printf("  zrdput <addr> <hex> <sum> write up to 256 bytes, verify, answer OK/ERR (tools/zrd.py)\n");
    printf("  echo on|off              console echo\n");
    printf("  pins, stats, rtl         as before\n");
    printf("  zrdstate                 Z80 RAM disk registers as tracked\n");
    printf("  zrdread <addr> [len]     hex dump, addr hex, len hex (default 100, max 1000)\n");
    printf("  zrdbackup [kb]           whole 4 MB to SD ZRMD/ZRDnnn.BIN, bursts of kb KB (default 4)\n");
    printf("  zrdcmp <file> [kb]       compare the RAM disk with a 4 MB image on the SD card\n");
    printf("  zrddump <addr> <len>     hex lines for tools/zrd.py (addr, len hex)\n");
    printf("  sd, ls [dir]             SD card\n");
}

static void cmd_stats(void) {
    memset((void *)port_r, 0, sizeof(port_r));
    memset((void *)port_w, 0, sizeof(port_w));
    sleep_ms(1000);
    printf("port   reads/s  writes/s\n");
    for (int p = 0; p < 256; p++) {
        if (port_r[p] || port_w[p]) {
            printf("  %02X  %8lu  %8lu\n", p, (unsigned long)port_r[p], (unsigned long)port_w[p]);
        }
    }
    printf("sniffer FIFO overflows so far: %lu\n", (unsigned long)sniffer_overflows());
}

static void cmd_zrdstate(void) {
    zrd_shadow_t s = zrd_shadow();
    printf("Z80 accesses to 60h-63h: %lu", (unsigned long)s.accesses);
    if (s.accesses) {
        printf(", last %lu ms ago", (unsigned long)((time_us_32() - s.last_access_us) / 1000u));
    }
    printf("\n  61h %s %02X, 62h %s %02X, 63h %s %02X (MAP1=%u MAP2=%u), 60h accesses since 61h: %u\n",
           s.known61 ? "=" : "?", s.r61, s.known62 ? "=" : "?", s.r62, s.known63 ? "=" : "?", s.r63,
           (s.r63 >> 6) & 1u, (s.r63 >> 7) & 1u, s.n60);
    if (!s.known63) {
        printf("  63h not seen since the Pico started: a backup writes 00h there afterwards (MAP 00, bank 0)\n");
    }
}

// read with retries: the Z80 may be using the RAM disk right now
static const char *zrd_read_retry(uint32_t addr, uint8_t *buf, uint32_t len) {
    const char *err = NULL;
    for (int tries = 0; tries < 500; tries++) {
        err = zrd_read(addr, buf, len, IDLE_MS);
        if (!err || strstr(err, "using") == NULL) {
            return err;
        }
        sleep_ms(10);
    }
    return err;
}

static void cmd_zrdread(const char *a1, const char *a2) {
    if (!a1) {
        printf("usage: zrdread <addr> [len]  (hex)\n");
        return;
    }
    uint32_t addr = (uint32_t)strtoul(a1, NULL, 16);
    uint32_t len = a2 ? (uint32_t)strtoul(a2, NULL, 16) : 0x100;
    if (len == 0 || len > 0x1000) {
        len = 0x100;
    }
    const char *err = zrd_read_retry(addr, burst, len);
    if (err) {
        printf("zrdread: %s\n", err);
        return;
    }
    for (uint32_t i = 0; i < len; i += 16) {
        printf("%06lX ", (unsigned long)(addr + i));
        for (uint32_t j = 0; j < 16 && i + j < len; j++) {
            printf(" %02X", burst[i + j]);
        }
        printf("  ");
        for (uint32_t j = 0; j < 16 && i + j < len; j++) {
            uint8_t b = burst[i + j] & 0x7F;
            putchar(b >= 0x20 && b < 0x7F ? b : '.');
        }
        printf("\n");
    }
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

static bool sd_mount(void) {
    if (mounted) {
        return true;
    }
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
    mounted = true;
    return true;
}

static uint32_t burst_size(const char *a) {
    uint32_t kb = a ? (uint32_t)strtoul(a, NULL, 10) : 4;
    if (kb == 0 || kb * 1024u > BURST_MAX) {
        kb = 4;
    }
    return kb * 1024u;
}

static void cmd_zrdbackup(const char *a1) {
    const uint32_t bs = burst_size(a1);
    if (!sd_mount()) {
        return;
    }
    f_mkdir("0:/ZRMD");
    char name[32];
    FIL f;
    int n;
    for (n = 0; n < 1000; n++) {            // first free ZRMD/ZRDnnn.BIN
        snprintf(name, sizeof(name), "0:/ZRMD/ZRD%03d.BIN", n);
        if (f_open(&f, name, FA_CREATE_NEW | FA_WRITE) == FR_OK) {
            break;
        }
    }
    if (n == 1000) {
        printf("no free file name\n");
        return;
    }
    printf("backup of 4 MB to %s in bursts of %lu KB...\n", name + 3, (unsigned long)(bs / 1024));
    stdio_flush();
    uint32_t crc = 0, t0 = time_us_32(), bus_us = 0, waits = 0;
    for (uint32_t addr = 0; addr < ZRD_SIZE; addr += bs) {
        uint32_t t = time_us_32();
        const char *err = zrd_read_retry(addr, burst, bs);
        bus_us += time_us_32() - t;
        if (err) {
            printf("\nat %06lX: %s\n", (unsigned long)addr, err);
            f_close(&f);
            return;
        }
        UINT written;
        if (f_write(&f, burst, bs, &written) != FR_OK || written != bs) {
            printf("\nSD write failed at %06lX\n", (unsigned long)addr);
            f_close(&f);
            return;
        }
        crc = crc32_update(crc, burst, bs);
        if ((addr & 0x7FFFFu) == 0) {
            printf(".");                    // a dot every 512 KB
            stdio_flush();
        }
        sleep_us(1000);                     // let the Z80 run between the bursts
        waits++;
    }
    f_close(&f);
    printf("\ndone in %lu ms (reading incl. retries %lu ms), CRC32 %08lX\n",
           (unsigned long)((time_us_32() - t0) / 1000), (unsigned long)(bus_us / 1000), (unsigned long)crc);
    bm_times_t bt = bm_last_times();
    printf("last session: /HOLD -> /HLDA %lu ns, bus held %lu us\n", (unsigned long)bt.grant_ns,
           (unsigned long)(bt.held_ns / 1000));
}

static void cmd_zrdcmp(const char *file, const char *a2) {
    static uint8_t img[BURST_MAX];
    if (!file) {
        printf("usage: zrdcmp <file> [kb]\n");
        return;
    }
    const uint32_t bs = burst_size(a2);
    if (!sd_mount()) {
        return;
    }
    char path[96];
    snprintf(path, sizeof(path), "0:/%s", file);
    FIL f;
    FRESULT fr = f_open(&f, path, FA_READ);
    if (fr != FR_OK) {
        printf("f_open %s: %s\n", path, FRESULT_str(fr));
        return;
    }
    uint32_t diff = 0, first_diff = 0xFFFFFFFFu, diff_pages = 0;
    for (uint32_t addr = 0; addr < ZRD_SIZE; addr += bs) {
        const char *err = zrd_read_retry(addr, burst, bs);
        if (err) {
            printf("at %06lX: %s\n", (unsigned long)addr, err);
            break;
        }
        UINT got;
        if (f_read(&f, img, bs, &got) != FR_OK || got != bs) {
            printf("file shorter than 4 MB (at %06lX)\n", (unsigned long)addr);
            break;
        }
        for (uint32_t p = 0; p < bs; p += 256) {
            bool page_differs = false;
            for (uint32_t i = p; i < p + 256; i++) {
                if (burst[i] != img[i]) {
                    diff++;
                    page_differs = true;
                    if (first_diff == 0xFFFFFFFFu) {
                        first_diff = addr + i;
                    }
                }
            }
            diff_pages += page_differs;
        }
        sleep_us(1000);
    }
    f_close(&f);
    printf("%lu bytes differ in %lu pages of 256 B", (unsigned long)diff, (unsigned long)diff_pages);
    if (diff) {
        printf(", first at %06lX", (unsigned long)first_diff);
    }
    printf("\n");
}

// hex lines for the PC: "<addr 6 hex> <32 bytes as 64 hex> <sum of the bytes mod 256, 2 hex>"
static void cmd_zrddump(const char *a1, const char *a2) {
    if (!a1 || !a2) {
        printf("usage: zrddump <addr> <len>  (hex)\n");
        return;
    }
    uint32_t addr = (uint32_t)strtoul(a1, NULL, 16), len = (uint32_t)strtoul(a2, NULL, 16);
    static char line[96];
    while (len) {
        uint32_t n = len < 4096 ? len : 4096;
        const char *err = zrd_read_retry(addr, burst, n);
        if (err) {
            printf("ERROR %06lX %s\n", (unsigned long)addr, err);
            return;
        }
        for (uint32_t i = 0; i < n; i += 32) {
            uint32_t m = n - i < 32 ? n - i : 32;
            int pos = snprintf(line, sizeof(line), "%06lX ", (unsigned long)(addr + i));
            uint8_t sum = 0;
            for (uint32_t j = 0; j < m; j++) {
                pos += snprintf(line + pos, sizeof(line) - pos, "%02X", burst[i + j]);
                sum += burst[i + j];
            }
            snprintf(line + pos, sizeof(line) - pos, " %02X\n", sum);
            fputs(line, stdout);
        }
        addr += n;
        len -= n;
    }
    printf("END\n");
}

// ---- writing ----

static const char *zrd_write_retry(uint32_t addr, const uint8_t *buf, uint32_t len) {
    const char *err = NULL;
    for (int tries = 0; tries < 500; tries++) {
        err = zrd_write(addr, buf, len, IDLE_MS);
        if (!err || strstr(err, "using") == NULL) {
            return err;
        }
        sleep_ms(10);
    }
    return err;
}

// write and read back; returns NULL, an error text, or "verify failed" (and the first differing offset)
static const char *write_verified(uint32_t addr, const uint8_t *buf, uint32_t len, uint32_t *bad_at) {
    static uint8_t back[BURST_MAX];
    const char *err = zrd_write_retry(addr, buf, len);
    if (!err) {
        err = zrd_read_retry(addr, back, len);
    }
    if (!err) {
        for (uint32_t i = 0; i < len; i++) {
            if (back[i] != buf[i]) {
                if (bad_at) {
                    *bad_at = addr + i;
                }
                return "verify failed";
            }
        }
    }
    return err;
}

// One page: keep the original, write a pattern, verify, write the original back, verify.
// The RAM disk ends exactly as it was.
static void cmd_zrdtest(const char *a1) {
    static uint8_t orig[256], pat[256];
    uint32_t addr = a1 ? (uint32_t)strtoul(a1, NULL, 16) : 0x3FFF00;
    addr &= ~0xFFu;
    const char *err = zrd_read_retry(addr, orig, 256);
    if (err) {
        printf("read original: %s\n", err);
        return;
    }
    for (int round = 0; round < 3; round++) {
        for (int i = 0; i < 256; i++) {     // 0: counter, 1: inverted counter, 2: 55/AA
            pat[i] = round == 0 ? (uint8_t)i : round == 1 ? (uint8_t)~i : ((i & 1) ? 0xAA : 0x55);
        }
        uint32_t bad = 0;
        err = write_verified(addr, pat, 256, &bad);
        printf("pattern %d at %06lX: %s", round, (unsigned long)addr, err ? err : "OK");
        if (err && bad) {
            printf(" (first at %06lX)", (unsigned long)bad);
        }
        printf("\n");
        if (err) {
            break;
        }
    }
    uint32_t bad = 0;
    const char *err2 = write_verified(addr, orig, 256, &bad);
    printf("original written back: %s\n", err2 ? err2 : "OK, the page is as before");
    printf("zrdtest %s\n", (!err && !err2) ? "PASSED" : "FAILED");
}

// Write a 4 MB image file from the SD card into the RAM disk, every burst verified.
static void cmd_zrdload(const char *file, const char *a2) {
    if (!file) {
        printf("usage: zrdload <file> [kb]\n");
        return;
    }
    const uint32_t bs = burst_size(a2);
    if (!sd_mount()) {
        return;
    }
    char path[96];
    snprintf(path, sizeof(path), "0:/%s", file);
    FIL f;
    FRESULT fr = f_open(&f, path, FA_READ);
    if (fr != FR_OK) {
        printf("f_open %s: %s\n", path, FRESULT_str(fr));
        return;
    }
    if (f_size(&f) != ZRD_SIZE) {
        printf("%s has %lu bytes, not 4 MB\n", path, (unsigned long)f_size(&f));
        f_close(&f);
        return;
    }
    printf("writing %s into the RAM disk, bursts of %lu KB, verified...\n", file, (unsigned long)(bs / 1024));
    stdio_flush();
    uint32_t t0 = time_us_32(), crc = 0;
    for (uint32_t addr = 0; addr < ZRD_SIZE; addr += bs) {
        UINT got;
        if (f_read(&f, burst, bs, &got) != FR_OK || got != bs) {
            printf("\nSD read failed at %06lX\n", (unsigned long)addr);
            f_close(&f);
            return;
        }
        uint32_t bad = 0;
        const char *err = write_verified(addr, burst, bs, &bad);
        if (err) {
            printf("\nat %06lX: %s (first bad byte %06lX)\n", (unsigned long)addr, err, (unsigned long)bad);
            f_close(&f);
            return;
        }
        crc = crc32_update(crc, burst, bs);
        if ((addr & 0x7FFFFu) == 0) {
            printf(".");
            stdio_flush();
        }
        sleep_us(1000);                     // let the Z80 run between the bursts
    }
    f_close(&f);
    printf("\ndone in %lu ms, CRC32 %08lX. If the image differs from what CP/M had, reset SAPI (rtl).\n",
           (unsigned long)((time_us_32() - t0) / 1000), (unsigned long)crc);
}

static int hexval(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

// zrdput <addr> <hex bytes> <sum mod 256>: for programs on the PC. One answer line: OK <addr> or ERR <why>.
static void cmd_zrdput(const char *a1, const char *a2, const char *a3) {
    static uint8_t data[256];
    if (!a1 || !a2 || !a3) {
        printf("ERR usage\n");
        return;
    }
    uint32_t addr = (uint32_t)strtoul(a1, NULL, 16);
    size_t hl = strlen(a2);
    if (hl == 0 || hl % 2 || hl > 512) {
        printf("ERR length\n");
        return;
    }
    uint8_t sum = 0;
    for (size_t i = 0; i < hl / 2; i++) {
        int h = hexval(a2[2 * i]), l = hexval(a2[2 * i + 1]);
        if (h < 0 || l < 0) {
            printf("ERR hex\n");
            return;
        }
        data[i] = (uint8_t)(h * 16 + l);
        sum += data[i];
    }
    if (sum != (uint8_t)strtoul(a3, NULL, 16)) {
        printf("ERR checksum\n");
        return;
    }
    uint32_t bad = 0;
    const char *err = write_verified(addr, data, (uint32_t)(hl / 2), &bad);
    if (err) {
        printf("ERR %s %06lX\n", err, (unsigned long)bad);
    } else {
        printf("OK %06lX\n", (unsigned long)addr);
    }
}

static void cmd_ls(const char *path) {
    if (!sd_mount()) {
        return;
    }
    DIR dir;
    FILINFO fi;
    char p[96];
    snprintf(p, sizeof(p), "0:/%s", path ? path : "");
    if (f_opendir(&dir, p) != FR_OK) {
        printf("cannot open %s\n", p);
        return;
    }
    while (f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
        printf("  %-44s %10lu%s\n", fi.fname, (unsigned long)fi.fsize, (fi.fattrib & AM_DIR) ? "  <DIR>" : "");
    }
    f_closedir(&dir);
}

static void cmd_rtl(void) {
    if (!dpi_bus_sapi_running()) {
        printf("SAPI is not running, nothing to do\n");
        return;
    }
    gpio_set_dir(DPI_PIN_RTL, GPIO_OUT);    // /RTL is open-drain: output 0 = pulled low
    sleep_ms(100);
    gpio_set_dir(DPI_PIN_RTL, GPIO_IN);
    printf("SAPI reset\n");
}

static void execute(char *line) {
    char *cmd = strtok(line, " ");
    char *a1 = strtok(NULL, " ");
    char *a2 = strtok(NULL, " ");
    char *a3 = strtok(NULL, " ");

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
        printf("SAPI running: %s\n", dpi_bus_sapi_running() ? "yes" : "no");
    } else if (strcmp(cmd, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(cmd, "rtl") == 0) {
        cmd_rtl();
    } else if (strcmp(cmd, "zrdstate") == 0) {
        cmd_zrdstate();
    } else if (strcmp(cmd, "zrdread") == 0) {
        cmd_zrdread(a1, a2);
    } else if (strcmp(cmd, "zrdbackup") == 0) {
        cmd_zrdbackup(a1);
    } else if (strcmp(cmd, "zrdcmp") == 0) {
        cmd_zrdcmp(a1, a2);
    } else if (strcmp(cmd, "zrddump") == 0) {
        cmd_zrddump(a1, a2);
    } else if (strcmp(cmd, "zrdtest") == 0) {
        cmd_zrdtest(a1);
    } else if (strcmp(cmd, "zrdload") == 0) {
        cmd_zrdload(a1, a2);
    } else if (strcmp(cmd, "zrdput") == 0) {
        cmd_zrdput(a1, a2, a3);
    } else if (strcmp(cmd, "echo") == 0) {
        console_set_echo(!(a1 && strcmp(a1, "off") == 0));
    } else if (strcmp(cmd, "sd") == 0) {
        printf("%s\n", sd_mount() ? "SD mounted" : "SD not mounted");
    } else if (strcmp(cmd, "ls") == 0) {
        cmd_ls(a1);
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    // Bus pins first: until now they are in the reset state (isolated, pull-down on).
    dpi_bus_init_passive();
    bm_init();
    dpi_bus_monitor_start();

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed, no LED\n");
    }
    sniffer_init();
    sniffer_start_irq(on_cycle);

    bool led = false;
    absolute_time_t next_blink = get_absolute_time();
    while (true) {
        if (time_reached(next_blink)) {         // heartbeat LED
            led = !led;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
            next_blink = delayed_by_ms(next_blink, 500);
        }
        console_poll(print_help, execute);
    }
}
