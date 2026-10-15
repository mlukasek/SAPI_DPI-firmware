// DPI firmware, step 13d: Repository API with the SD card (part 1: paths and directories)
//
// common/repo (core 1) hands commands that need the SD card to core 0 (common/repo_fs, FatFs); the next Z80 access
// to B0h/B1h waits until core 0 is done. Names go to and from the Z80 in KOI-8cs2 (common/koi8).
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
    printf("\nDPI step 13d: Repository API with the SD card on %02Xh/%02Xh (paths and directories)\n",
           REPO_PORT_DEFAULT, REPO_PORT_DEFAULT + 1);
    printf("  repo <cmd> [p ...]  command, parameters (hex bytes or \"text\"), status, output\n");
    printf("  rdir [path]         READDIR, records decoded\n");
    printf("  rlist [path]        FILELIST, text records\n");
    printf("  rin 0|1 [n]         raw reads: 0 = status port, 1 = data port\n");
    printf("  rout 0|1 <hex>      raw write: 0 = command port, 1 = data port\n");
    printf("  fixture             create /DPITEST with test names\n");
    printf("  log [clear]         what the Z80 wrote to %02Xh\n", LOG_PORT);
    printf("  status, stats       framework counters, reads and writes per port during one second\n");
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
    FILINFO fi;
    if (f_stat("0:/DPI/SECRET.INI", &fi) != FR_OK) {
        f_mkdir("0:/DPI");
        printf("  0:/DPI/SECRET.INI (placeholder, no secret in it): %s\n",
               FRESULT_str(write_file("0:/DPI/SECRET.INI", "; placeholder - put the real one here with tools/sdput.py\r\n")));
    }
    if (f_stat("0:/DPI/DPI.INI", &fi) != FR_OK) {
        printf("  0:/DPI/DPI.INI: %s\n", FRESULT_str(write_file("0:/DPI/DPI.INI", "; DPI configuration (step 15)\r\n")));
    }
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

static void execute(char *line) {
    char *rest = NULL;
    char *cmd = strtok_r(line, " ", &rest);
    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "repo") == 0) {
        cmd_repo(rest);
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
    dpi_bus_monitor_start();
    stdio_init_all();

    bool sd = sd_mount();           // core 0 owns FatFs from now on
    devio_init();
    devio_set_cycle_hook(on_cycle);
    repo_init(REPO_PORT_DEFAULT);   // Repository API on B0h/B1h
    devio_start();                  // core 1

    while (true) {
        repo_service();             // SD card work of the Repository API
        if (devio_watchdog()) {
            printf("\n[devio] core 1 did not answer for 50 ms: the watchdog answered FFh\n");
        }
        if (repo_take_boot_request() && dpi_bus_sapi_running()) {
            printf("\n[repo] BOOT: resetting SAPI\n");
            rtl_pulse();
        }
        console_poll(print_help, execute);
        static bool told;
        if (!told && !sd) {
            told = true;
            printf("\n[repo] no SD card: file commands will fail\n");
        }
    }
}
