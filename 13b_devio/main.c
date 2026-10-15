// DPI firmware, step 13b: the port framework (common/devio) with a test device
//
// common/devio: the PIO asks a table of 256 ports through DMA whether an IN is ours; only then it pulls RDY and
// core 1 answers. Writes come from the sniffer, also on core 1. Core 0 keeps USB, the console and a watchdog.
//
// Test device (for z80/porttest.bin, which reads B0h and writes the byte back to B1h):
//   IN  B0h -> 00, 01, 02, ... (a counter)
//   OUT B1h -> must be the byte just served; counted as good or bad
//
// Commands:
//   on | off            map / unmap the test device on B0h and B1h
//   test [n]            count n echoes and check them (default 10000)
//   status              framework counters
//   stats               reads and writes per port during one second (all cycles of the bus)
//   slow <us>           the read handler waits us before answering (watchdog test), slow 0 = normal
//   rtl, pins           as before

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/structs/timer.h"
#include "dpi_bus.h"
#include "console.h"
#include "devio.h"

#define TEST_IN   0xB0
#define TEST_ECHO 0xB1

// ---- test device: runs on core 1, from RAM ----

static volatile uint8_t next_value;
static volatile uint8_t last_served;
static volatile uint32_t echo_good, echo_bad;
static volatile uint8_t bad_got, bad_want;
static volatile uint32_t slow_us;      // 'slow': the read handler dawdles (watchdog test)
static bool wait_echo = true;          // 'wait on|off': OUT B1h waits for the handler (DEVIO_WRITE_WAIT) or not

static uint8_t __not_in_flash_func(test_read)(uint8_t port) {
    (void)port;
    if (slow_us) {
        uint32_t t0 = timer_hw->timerawl;
        while (timer_hw->timerawl - t0 < slow_us) {
        }
    }
    uint8_t v = next_value++;
    last_served = v;
    return v;
}

static void __not_in_flash_func(test_write)(uint8_t port, uint8_t data) {
    (void)port;
    if (data == last_served) {
        echo_good++;
    } else {
        bad_got = data;
        bad_want = last_served;
        echo_bad++;
    }
}

// ---- per-port statistics of all bus cycles (cycle hook, core 1) ----

static volatile uint32_t port_r[256], port_w[256];

static void __not_in_flash_func(count_cycle)(uint32_t pins) {
    uint8_t port = (uint8_t)(pins >> DPI_PIN_A0);
    if (!((pins >> DPI_PIN_IOR) & 1u)) {
        port_r[port]++;
    } else {
        port_w[port]++;
    }
}

// ---- console (core 0) ----

static void print_help(void) {
    printf("\nDPI step 13b: port framework (PIO + DMA table, core 1), test device on %02Xh/%02Xh\n",
           TEST_IN, TEST_ECHO);
    printf("  on | off           map / unmap the test device (IN %02Xh counter, OUT %02Xh echo check)\n",
           TEST_IN, TEST_ECHO);
    printf("  test [n]           check n echoes of z80/porttest.bin (default 10000)\n");
    printf("  status             framework counters\n");
    printf("  stats              reads and writes per port during one second\n");
    printf("  slow <us>          read handler waits us (watchdog test at 50 ms), slow 0 = normal\n");
    printf("  pins, rtl          bus pins, reset SAPI over /RTL\n");
}

static void cmd_status(void) {
    devio_stats_t s = devio_stats();
    printf("reads answered %lu, writes handled %lu, answered by the watchdog %lu, sniffer overflows %lu\n",
           (unsigned long)s.reads, (unsigned long)s.writes, (unsigned long)s.recoveries,
           (unsigned long)s.overflows);
    printf("echoes good %lu, bad %lu, clk_sys %lu kHz\n", (unsigned long)echo_good, (unsigned long)echo_bad,
           (unsigned long)(clock_get_hz(clk_sys) / 1000u));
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

static void cmd_test(uint32_t n) {
    devio_map(TEST_IN, TEST_IN, test_read, NULL, 0);
    devio_map(TEST_ECHO, TEST_ECHO, NULL, test_write, wait_echo ? DEVIO_WRITE_WAIT : 0);
    sleep_ms(10);
    echo_good = echo_bad = 0;
    absolute_time_t start = get_absolute_time();
    absolute_time_t timeout = make_timeout_time_ms(2000 + n / 10);
    while (echo_good + echo_bad < n && !time_reached(timeout)) {
        devio_watchdog();
    }
    int64_t us = absolute_time_diff_us(start, get_absolute_time());
    uint32_t total = echo_good + echo_bad;
    printf("%lu echoes in %lld ms (%lu per second): good %lu, bad %lu\n", (unsigned long)total,
           (long long)(us / 1000), (unsigned long)(us ? (uint64_t)total * 1000000u / (uint64_t)us : 0),
           (unsigned long)echo_good, (unsigned long)echo_bad);
    if (echo_bad) {
        printf("  last bad echo: got %02X, wanted %02X\n", bad_got, bad_want);
    }
    printf("test %s\n", (total >= n && echo_bad == 0) ? "PASSED" : "FAILED (is porttest.bin running?)");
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
    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "on") == 0) {
        devio_map(TEST_IN, TEST_IN, test_read, NULL, 0);
        devio_map(TEST_ECHO, TEST_ECHO, NULL, test_write, wait_echo ? DEVIO_WRITE_WAIT : 0);
        printf("test device on: IN %02Xh counter, OUT %02Xh echo check\n", TEST_IN, TEST_ECHO);
    } else if (strcmp(cmd, "off") == 0) {
        devio_unmap(TEST_IN, TEST_ECHO);
        printf("test device off\n");
    } else if (strcmp(cmd, "test") == 0) {
        cmd_test(a1 ? (uint32_t)strtoul(a1, NULL, 10) : 10000u);
    } else if (strcmp(cmd, "wait") == 0) {
        wait_echo = !(a1 && strcmp(a1, "off") == 0);
        devio_map(TEST_ECHO, TEST_ECHO, NULL, test_write, wait_echo ? DEVIO_WRITE_WAIT : 0);
        printf("OUT %02Xh %s\n", TEST_ECHO, wait_echo ? "waits for the handler" : "posted (no WAIT)");
    } else if (strcmp(cmd, "slow") == 0) {
        slow_us = a1 ? (uint32_t)strtoul(a1, NULL, 10) : 0;
        printf("read handler delay %lu us\n", (unsigned long)slow_us);
    } else if (strcmp(cmd, "status") == 0) {
        cmd_status();
    } else if (strcmp(cmd, "stats") == 0) {
        cmd_stats();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
        printf("SAPI running: %s\n", dpi_bus_sapi_running() ? "yes" : "no");
    } else if (strcmp(cmd, "rtl") == 0) {
        cmd_rtl();
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

#ifndef DPI_SYS_KHZ
#define DPI_SYS_KHZ DPI_SYS_KHZ_DEFAULT   // measured with 150000, 200000, 250000 (cmake -DDPI_SYS_KHZ=...)
#endif

int main(void) {
    dpi_bus_init_passive();         // bus pins first: inputs, no pulls
    dpi_clock_init(DPI_SYS_KHZ);    // 250 MHz: core 1 answers within one wait state
    dpi_bus_monitor_start();
    stdio_init_all();

    devio_init();
    devio_set_cycle_hook(count_cycle);
    devio_start();                  // core 1: answers our ports; none is mapped until 'on' or 'test'

    while (true) {
        if (devio_watchdog()) {
            printf("\n[devio] core 1 did not answer for 50 ms: the watchdog answered FFh\n");
        }
        console_poll(print_help, execute);
    }
}
