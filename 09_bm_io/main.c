// DPI firmware, step 9: the first bus master I/O cycles (JP1/JP2 on DPI-1L in BM, JP3 on ARB-1C in AEN)
//
// What to try here:
//  - common/bm.c: taking the bus and running I/O cycles like a Z80 would (bit-bang from RAM, cycle counter delays)
//  - common/: modules shared by the steps from phase 2 on (one copy, a CMake INTERFACE library)
//  - checking our own cycles with the sniffer (it sees the bus pins, so it sees the Pico's cycles too)
//
// Commands (type into the terminal, finish with Enter):
//   help                 list of commands
//   pins                 print all bus signals once
//   bmout <p> <d> [n]    n bus master writes of d to port p (hex), default 1
//   bmin <p> [n]         n bus master reads of port p (hex), histogram of the values
//   bmtest [n]           n sessions (default 1000): write a counter to B1h, read DSM-1V status 11h, check all
//   snoop [n], snoopw [n], stats, rtl   as in the previous steps

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "console.h"
#include "bm.h"
#include "hardware/structs/pads_bank0.h"

#define CAPTURE_MAX 4096
#define TEST_PORT   0xB1      // free port (docs/porty.md), written by bmtest
#define DSM_STATUS  0x11      // DSM-1V channel A UART status: b7 DR, b6 TBRE, b5-b0 = 1

static io_cycle_t capture[CAPTURE_MAX];

static void print_help(void) {
    printf("\nDPI step 9: bus master I/O (JP1/JP2 in BM)\n");
    printf("  help               this text\n");
    printf("  pins               print all bus signals once\n");
    printf("  bmout <p> <d> [n]  n bus master writes of d to port p (hex)\n");
    printf("  bmin <p> [n]       n bus master reads of port p (hex), histogram\n");
    printf("  bmtest [n]         n sessions (default 1000): write B1h, read 11h, check\n");
    printf("  snoop [n]          capture next n I/O cycles; snoopw [n] writes only\n");
    printf("  stats              reads and writes per port during one second\n");
    printf("  pwatch [s]         watch /RES, RDY, /HOLD, /HLDA, /RTL while SAPI is switched (default 60 s)\n");
    printf("  rtl                reset SAPI over /RTL\n");
}

static inline unsigned pin_level(uint pin) {
    return (dpi_bus_read() >> pin) & 1u;
}

static void print_capture(uint32_t count) {
    uint32_t i = 0;
    while (i < count) {
        uint32_t run = 1;
        while (i + run < count && capture[i + run].kind == capture[i].kind &&
               capture[i + run].addr == capture[i].addr && capture[i + run].data == capture[i].data) {
            run++;
        }
        printf("%9lu us  %c %02X %02X", (unsigned long)(capture[i].t_us - capture[0].t_us),
               capture[i].kind, capture[i].addr, capture[i].data);
        if (run > 1) {
            printf("   x%lu", (unsigned long)run);
        }
        printf("\n");
        i += run;
    }
}

static void cmd_snoop(uint32_t n, bool reads) {
    if (n == 0 || n > CAPTURE_MAX) {
        n = (n == 0) ? 64 : CAPTURE_MAX;
    }
    sniffer_flush();
    uint32_t count = 0;
    while (count < n) {
        if (sniffer_poll(&capture[count], reads, true)) {
            count++;
        } else if (console_key_pressed()) {
            break;
        }
    }
    printf("captured %lu\n", (unsigned long)count);
    print_capture(count);
}

static uint32_t stats(bool print) {
    static uint32_t r[256], w[256];
    memset(r, 0, sizeof(r));
    memset(w, 0, sizeof(w));
    sniffer_flush();
    io_cycle_t c;
    uint32_t total = 0;
    absolute_time_t end = make_timeout_time_ms(1000);
    while (!time_reached(end)) {
        if (sniffer_poll(&c, true, true)) {
            if (c.kind == 'R') r[c.addr]++; else w[c.addr]++;
            total++;
        }
    }
    if (print) {
        printf("port   reads/s  writes/s\n");
        for (int port = 0; port < 256; port++) {
            if (r[port] || w[port]) {
                printf("  %02X  %8lu  %8lu\n", port, (unsigned long)r[port], (unsigned long)w[port]);
            }
        }
    }
    return total;
}

static void print_times(void) {
    bm_times_t t = bm_last_times();
    printf("last session: /HOLD -> /HLDA %lu ns, bus held %lu ns, /HLDA back %lu ns\n",
           (unsigned long)t.grant_ns, (unsigned long)t.held_ns, (unsigned long)t.release_ns);
}

static void cmd_bmout(const char *a1, const char *a2, const char *a3) {
    if (!a1 || !a2) {
        printf("usage: bmout <port> <data> [n]  (hex, hex, decimal)\n");
        return;
    }
    uint8_t port = (uint8_t)strtoul(a1, NULL, 16), data = (uint8_t)strtoul(a2, NULL, 16);
    uint32_t n = a3 ? (uint32_t)strtoul(a3, NULL, 10) : 1;
    sniffer_flush();
    uint32_t seen = 0, right = 0;
    for (uint32_t i = 0; i < n; i++) {
        const char *err = bm_begin();
        if (!err) {
            bm_out(port, data);
            err = bm_end();
        }
        if (err) {
            printf("session %lu: %s\n", (unsigned long)i, err);
            return;
        }
        io_cycle_t c;                   // the sniffer saw our own write on the bus pins
        while (sniffer_poll(&c, false, true)) {
            seen++;
            right += (c.addr == port && c.data == data);
        }
        sleep_us(200);
    }
    printf("%lu write(s) of %02X to port %02X, sniffer saw %lu, %lu correct\n",
           (unsigned long)n, data, port, (unsigned long)seen, (unsigned long)right);
    print_times();
}

static void cmd_bmin(const char *a1, const char *a2) {
    if (!a1) {
        printf("usage: bmin <port> [n]  (hex, decimal)\n");
        return;
    }
    static uint32_t hist[256];
    memset(hist, 0, sizeof(hist));
    uint8_t port = (uint8_t)strtoul(a1, NULL, 16);
    uint32_t n = a2 ? (uint32_t)strtoul(a2, NULL, 10) : 1;
    for (uint32_t i = 0; i < n; i++) {
        uint8_t v = 0;
        const char *err = bm_begin();
        if (!err) {
            v = bm_in(port);
            err = bm_end();
        }
        if (err) {
            printf("session %lu: %s\n", (unsigned long)i, err);
            return;
        }
        hist[v]++;
        sleep_us(200);
    }
    printf("%lu read(s) of port %02X:", (unsigned long)n, port);
    for (int v = 0; v < 256; v++) {
        if (hist[v]) {
            printf("  %02X x%lu", v, (unsigned long)hist[v]);
        }
    }
    printf("\n");
    print_times();
}

// n sessions, each: write the session counter to TEST_PORT, read DSM_STATUS.
// The sniffer must see every write with the right data; the status must look like a 6402 UART status.
static void cmd_bmtest(uint32_t n) {
    if (n == 0) {
        n = 1000;
    }
    uint32_t before = stats(false);
    sniffer_flush();
    uint32_t seen = 0, wrong = 0, missing = 0, max_grant = 0, max_held = 0;
    static uint32_t status_hist[256];
    memset(status_hist, 0, sizeof(status_hist));
    for (uint32_t i = 0; i < n; i++) {
        const char *err = bm_begin();
        uint8_t st = 0;
        if (!err) {
            bm_out(TEST_PORT, (uint8_t)i);
            st = bm_in(DSM_STATUS);
            err = bm_end();
        }
        if (err) {
            printf("session %lu: %s\n", (unsigned long)i, err);
            return;
        }
        status_hist[st]++;
        bm_times_t t = bm_last_times();
        max_grant = t.grant_ns > max_grant ? t.grant_ns : max_grant;
        max_held = t.held_ns > max_held ? t.held_ns : max_held;

        // our write and our read are in the sniffer FIFOs now (the Z80 had no bus meanwhile)
        io_cycle_t c;
        bool got_write = false;
        while (sniffer_poll(&c, false, true)) {
            seen++;
            if (c.addr == TEST_PORT && c.data == (uint8_t)i) {
                got_write = true;
            } else if (c.addr == TEST_PORT) {
                wrong++;
            }
        }
        missing += got_write ? 0 : 1;
        sleep_us(500);              // let the Z80 run between the sessions
    }
    uint32_t after = stats(false);
    printf("%lu sessions: writes seen %lu, wrong data %lu, missing %lu\n",
           (unsigned long)n, (unsigned long)seen, (unsigned long)wrong, (unsigned long)missing);
    printf("DSM-1V status 11h:");
    for (int v = 0; v < 256; v++) {
        if (status_hist[v]) {
            printf("  %02X x%lu", v, (unsigned long)status_hist[v]);
        }
    }
    printf("\nmax /HOLD -> /HLDA %lu ns, max bus held %lu ns\n", (unsigned long)max_grant, (unsigned long)max_held);
    printf("Z80 I/O cycles per second before %lu, after %lu\n", (unsigned long)before, (unsigned long)after);
    printf("bmtest %s\n", (wrong == 0 && missing == 0) ? "PASSED" : "FAILED");
}

// Watch what the Pico reads while SAPI is switched off and on: /RES, RDY, /HOLD, /HLDA, /RTL and
// "both /IOR and /IOW low", printed on every change with the time. The strobes alone change all the time
// while the Z80 runs, so only their "both low" state is watched.
static void cmd_pwatch(uint32_t seconds) {
    if (seconds == 0) {
        seconds = 60;
    }
    const uint32_t mask = (1u << DPI_PIN_RES) | (1u << DPI_PIN_RDY) | (1u << DPI_PIN_INT_HOLD) |
                          (1u << DPI_PIN_INTA_HLDA) | (1u << DPI_PIN_RTL);
    printf("watching for %lu s: /RES RDY /HOLD /HLDA /RTL, strobes both low, sapi_running\n", (unsigned long)seconds);
    uint32_t t0 = time_us_32();
    uint32_t last = 0xFFFFFFFFu;
    absolute_time_t end = make_timeout_time_ms(seconds * 1000u);
    while (!time_reached(end)) {
        uint32_t pins = dpi_bus_read();
        bool both_low = !((pins >> DPI_PIN_IOR) & 1u) && !((pins >> DPI_PIN_IOW) & 1u);
        uint32_t state = (pins & mask) | (both_low ? 1u : 0u) | (dpi_bus_sapi_running() ? 2u : 0u);
        if (state != last) {
            printf("%10.3f ms  /RES=%lu RDY=%lu /HOLD=%lu /HLDA=%lu /RTL=%lu  strobes_both_low=%u  sapi_running=%u\n",
                   (time_us_32() - t0) / 1000.0,
                   (unsigned long)((pins >> DPI_PIN_RES) & 1u), (unsigned long)((pins >> DPI_PIN_RDY) & 1u),
                   (unsigned long)((pins >> DPI_PIN_INT_HOLD) & 1u), (unsigned long)((pins >> DPI_PIN_INTA_HLDA) & 1u),
                   (unsigned long)((pins >> DPI_PIN_RTL) & 1u), both_low, (state & 2u) ? 1u : 0u);
            last = state;
        }
    }
    printf("done\n");
}

// Diagnostics for /RES (GP21) reading 0 after SAPI power-on although the bus /RES is high (Saleae):
// print the pad register, then switch the input buffer off and on again and read the pin before and after.
static void cmd_resdiag(void) {
    uint32_t pad = pads_bank0_hw->io[DPI_PIN_RES];
    printf("GP21 pad register %08lX: IE=%lu OD=%lu PUE=%lu PDE=%lu SCHMITT=%lu ISO=%lu DRIVE=%lu SLEW=%lu\n",
           (unsigned long)pad,
           (unsigned long)((pad & PADS_BANK0_GPIO0_IE_BITS) != 0), (unsigned long)((pad & PADS_BANK0_GPIO0_OD_BITS) != 0),
           (unsigned long)((pad & PADS_BANK0_GPIO0_PUE_BITS) != 0), (unsigned long)((pad & PADS_BANK0_GPIO0_PDE_BITS) != 0),
           (unsigned long)((pad & PADS_BANK0_GPIO0_SCHMITT_BITS) != 0), (unsigned long)((pad & PADS_BANK0_GPIO0_ISO_BITS) != 0),
           (unsigned long)((pad & PADS_BANK0_GPIO0_DRIVE_BITS) >> PADS_BANK0_GPIO0_DRIVE_LSB),
           (unsigned long)((pad & PADS_BANK0_GPIO0_SLEWFAST_BITS) != 0));
    printf("GPIO function %u, dir %s\n", (unsigned)gpio_get_function(DPI_PIN_RES), gpio_get_dir(DPI_PIN_RES) ? "out" : "in");
    uint32_t ior_before = 0;
    io_cycle_t c;
    sniffer_flush();
    absolute_time_t end = make_timeout_time_ms(100);
    while (!time_reached(end)) {
        if (sniffer_poll(&c, true, true)) {
            ior_before++;
        }
    }
    printf("/RES reads %u, I/O cycles on the bus in 100 ms: %lu%s\n", pin_level(DPI_PIN_RES), (unsigned long)ior_before,
           (!pin_level(DPI_PIN_RES) && ior_before) ? "  <- contradiction: the Z80 runs, so /RES must be high" : "");
    gpio_set_input_enabled(DPI_PIN_RES, false);
    sleep_us(100);
    gpio_set_input_enabled(DPI_PIN_RES, true);
    sleep_us(100);
    printf("after input buffer off/on: /RES reads %u\n", pin_level(DPI_PIN_RES));
    gpio_set_input_hysteresis_enabled(DPI_PIN_RES, false);
    sleep_us(100);
    printf("Schmitt trigger off: /RES reads %u\n", pin_level(DPI_PIN_RES));
    gpio_set_input_hysteresis_enabled(DPI_PIN_RES, true);
    sleep_us(100);
    printf("Schmitt trigger on again: /RES reads %u\n", pin_level(DPI_PIN_RES));
}

static void cmd_rtl(void) {
    if (!pin_level(DPI_PIN_RES)) {
        printf("/RES is low: SAPI is off or already in reset, nothing to do\n");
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
    uint32_t n1 = a1 ? (uint32_t)strtoul(a1, NULL, 0) : 0;

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else if (strcmp(cmd, "bmout") == 0) {
        cmd_bmout(a1, a2, a3);
    } else if (strcmp(cmd, "bmin") == 0) {
        cmd_bmin(a1, a2);
    } else if (strcmp(cmd, "bmtest") == 0) {
        cmd_bmtest(n1);
    } else if (strcmp(cmd, "snoop") == 0) {
        cmd_snoop(n1, true);
    } else if (strcmp(cmd, "snoopw") == 0) {
        cmd_snoop(n1, false);
    } else if (strcmp(cmd, "stats") == 0) {
        stats(true);
    } else if (strcmp(cmd, "resdiag") == 0) {
        cmd_resdiag();
    } else if (strcmp(cmd, "pwatch") == 0) {
        cmd_pwatch(n1);
    } else if (strcmp(cmd, "rtl") == 0) {
        cmd_rtl();
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    // Bus pins first: until now they are in the reset state (isolated, pull-down on).
    dpi_bus_init_passive();
    bm_init();
    dpi_bus_monitor_start();    // "SAPI running" = conditions met continuously for 200 ms (common/dpi_bus.c)

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed, no LED\n");
    }
    sniffer_init();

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
