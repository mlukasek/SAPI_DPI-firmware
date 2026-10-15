// DPI firmware, step 13c: the Repository API core (common/repo) on B0h/B1h, without the SD card yet
//
// The protocol state machine runs in the devio handlers on core 1. The console drives the same state machine
// (repo_in / repo_out) to test it without SAPI, and z80/repotest.bin tests it from the Z80: it runs a table of
// commands and writes everything it reads to port BFh, which no card decodes; the sniffer records those writes.
//
// Commands:
//   repo <cmd> [p ...]   one whole sequence: command, parameters (hex bytes or "text"), 4 status bytes, output
//   rin 0|1 [n]          n raw reads of the status (0) or data (1) port
//   rout 0|1 <hex>       one raw write to the command (0) or data (1) port
//   log [clear]          bytes the Z80 wrote to BFh (repotest.bin)
//   status, stats, pins, rtl

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "dpi_bus.h"
#include "console.h"
#include "devio.h"
#include "repo.h"

#define LOG_PORT 0xBF
#define LOG_SIZE 1024u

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

// ---- console (core 0) ----

static void print_help(void) {
    printf("\nDPI step 13c: Repository API core on %02Xh/%02Xh (no SD card yet)\n", REPO_PORT_DEFAULT,
           REPO_PORT_DEFAULT + 1);
    printf("  repo <cmd> [p ...]  command, parameters (hex bytes or \"text\"), status, output\n");
    printf("  rin 0|1 [n]         raw reads: 0 = status port, 1 = data port\n");
    printf("  rout 0|1 <hex>      raw write: 0 = command port, 1 = data port\n");
    printf("  log [clear]         what the Z80 wrote to %02Xh (z80/repotest.bin)\n", LOG_PORT);
    printf("  status, stats       framework counters, reads and writes per port during one second\n");
    printf("  pins, rtl           bus pins, reset SAPI over /RTL\n");
}

static void print_bytes(const uint8_t *b, uint32_t n) {
    for (uint32_t i = 0; i < n; i++) {
        printf(" %02X", b[i]);
    }
    printf("  |");
    for (uint32_t i = 0; i < n; i++) {
        putchar(b[i] >= 0x20 && b[i] < 0x7F ? b[i] : '.');
    }
    printf("|\n");
}

static void print_status(const uint8_t s[4]) {
    printf("status %02X %02X %02X %02X:", s[0], s[1], s[2], s[3]);
    if (s[0] & REPO_ST_PARAMRQ) printf(" PARAMRQ");
    if (s[0] & REPO_ST_DOUTRQ) printf(" DOUTRQ");
    if (s[0] & REPO_ST_IN_PROGRESS) printf(" IN_PROGRESS");
    if (s[0] & REPO_ST_ERROR) printf(" ERROR %u", s[2]);
    else if (s[0] & (REPO_ST_PARAMRQ | REPO_ST_DOUTRQ)) printf(" count %u", s[2]);
    printf(", command %02X\n", s[1]);
}

// repo <cmd> [p ...]: the parameters are hex bytes or "text" (sent with a 00 terminator); no spaces in a text
static void cmd_repo(char *args) {
    char *tok = strtok(args, " ");
    if (!tok) {
        printf("usage: repo <cmd> [hex bytes or \"text\" ...]\n");
        return;
    }
    repo_out(0, (uint8_t)strtoul(tok, NULL, 16));
    while ((tok = strtok(NULL, " ")) != NULL) {
        if (tok[0] == '"') {
            for (char *p = tok + 1; *p && *p != '"'; p++) {
                repo_out(1, (uint8_t)*p);
            }
            repo_out(1, 0x00);
        } else {
            repo_out(1, (uint8_t)strtoul(tok, NULL, 16));
        }
    }
    uint8_t s[4];
    for (int i = 0; i < 4; i++) {
        s[i] = repo_in(0);
    }
    print_status(s);
    if ((s[0] & REPO_ST_DOUTRQ) && !(s[0] & REPO_ST_ERROR)) {
        uint8_t out[256];
        uint32_t n = s[2];
        for (uint32_t i = 0; i < n; i++) {
            out[i] = repo_in(1);
        }
        printf("output %lu:", (unsigned long)n);
        print_bytes(out, n);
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
    sleep_ms(1000);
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
    } else if (strcmp(cmd, "log") == 0) {
        cmd_log(a1);
    } else if (strcmp(cmd, "status") == 0) {
        devio_stats_t s = devio_stats();
        printf("reads answered %lu, writes handled %lu, answered by the watchdog %lu, sniffer overflows %lu\n",
               (unsigned long)s.reads, (unsigned long)s.writes, (unsigned long)s.recoveries,
               (unsigned long)s.overflows);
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
    dpi_clock_init(DPI_SYS_KHZ_DEFAULT);   // 250 MHz: core 1 answers within one wait state (before the SD card)
    dpi_bus_monitor_start();
    stdio_init_all();

    devio_init();
    devio_set_cycle_hook(on_cycle);
    repo_init(REPO_PORT_DEFAULT);   // Repository API on B0h/B1h
    devio_start();                  // core 1

    while (true) {
        if (devio_watchdog()) {
            printf("\n[devio] core 1 did not answer for 50 ms: the watchdog answered FFh\n");
        }
        if (repo_take_boot_request() && dpi_bus_sapi_running()) {
            printf("\n[repo] BOOT: resetting SAPI\n");
            rtl_pulse();
        }
        console_poll(print_help, execute);
    }
}
