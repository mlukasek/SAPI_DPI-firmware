// DPI firmware for the DPI-1L and DPI-1 cards of the SAPI-1 (Raspberry Pi Pico 2 W). README.md has the overview.
//
// Core 1 answers the Z80 on the ports of the emulated devices (common/devio); core 0 runs this loop: the SD card,
// Wi-Fi, USB, the slow work of the cards and the console on USB (COM14 here).
//   Repository API (Unicard) on B0h/B1h (common/repo, repo_fs): files on the microSD, network (TCP/DNS, NET)
//   emulated cards from /DPI/DPI.INI (common/cards): DPP-1 + PMD32-SD, IDE-1, DSM-1 / DSM-1V, ZRD-1V / ZRMD-1, RTC
//   system time (common/systime, ntp), configuration (common/config), SD card as a USB disk (common/usb)
//   console: common/shell (help, editing, two modes), the commands in commands.c ('help' lists them)

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "sd_card.h"
#include "dpi_bus.h"
#include "board.h"
#include "shell.h"
#include "devio.h"
#include "repo.h"
#include "repo_fs.h"
#include "wifi.h"
#include "netgame.h"
#include "sdhealth.h"
#include "net.h"
#include "config.h"
#include "usb.h"
#include "cards.h"
#include "benchcheck.h"
#include "benchtest.h"
#include "systime.h"
#include "ntp.h"
#include "commands.h"
#include "telnet.h"
#include "serline.h"
#include "notice.h"
#include "button.h"
#include "web_api.h"
#include "web.h"
#include "stackmon.h"
#include "vsys.h"
#include "warm.h"
#include "printer.h"
#include "bm.h"
#include "pool.h"
#include "debug.h"
#if defined(DPI_BOARD_DPI1)
#include "sapimem.h"
#endif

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


void sapi_reset_pulse(void) {
    dpi_bus_rtl(true);
    sleep_ms(100);
    dpi_bus_rtl(false);
}

// the longest time of each part of the main loop (console 'bus loop'): whatever runs long here delays the emulated
// cards (a RAM disk block the Z80 waits for is loaded only when the loop gets to it)
static const char *const loop_names[] = {"repo", "wifi", "netgame", "usb", "cards", "other", "console"};
static uint32_t loop_max[7], loop_at[7];  // the longest, and when (ms since the start; 2026-10-21)

static uint32_t loop_mark(int i, uint32_t t) {
    uint32_t now = time_us_32();
    if (now - t > loop_max[i]) {
        loop_max[i] = now - t;
        loop_at[i] = to_ms_since_boot(get_absolute_time());
    }
    return now;
}

void loop_print(void) {
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    for (int i = 0; i < 7; i++) {
        printf("  %-8s %7lu us", loop_names[i], (unsigned long)loop_max[i]);
        if (loop_max[i]) printf("  %lu s ago", (unsigned long)((ms - loop_at[i]) / 1000u));
        printf("\n");
        loop_max[i] = 0;
    }
}

// bm_begin_retry (bm.h): no /HLDA because the Z80 waits in WAIT for core 0 (a Repository command, a RAM disk block,
// a track of RPD-1): do that work, then the Z80 goes on and gives the bus.
void bm_hold_refused(void) {
    repo_service();
    cards_serve_waits();
}

// a cold start that takes too long: SAPI goes on anyway (dpi_bus.h)
static int64_t cold_timeout(alarm_id_t id, void *user) {
    (void)id, (void)user;
    if (dpi_bus_wait_held()) dpi_bus_hold_wait(false);
    return 0;
}

// SAPI switched on: ECMON shows its menu. Its signature AA 55 00 at F792h (CHECK in ECMONM.MAC, also ECMONEC) may
// outlive a short power-off while the choice at 003Bh decays (3 -> 2 or 1); ECMON boots that choice without a check
// and hangs in a BIOS without its controller (2026-10-19). The DPI-1 clears the signature by bus master (in the
// RAM-1V mode its own memory). The Z80 runs ECMON from 0000h meanwhile: it copies itself to F000h first (~20 ms),
// it reads the signature only after that. Returns NULL or why not.
#define ECMON_CHECK 0xF792u
static const char *ecmon_menu(void) {
    if (!dpi_config.ecmon_menu) return "[bus] ecmon_menu=0";
#if defined(DPI_BOARD_DPI1)
    const char *err = bm_begin();
    if (err) return err;
    for (uint16_t a = ECMON_CHECK; a < ECMON_CHECK + 3u; a++) bm_mem_write(a, 0x00);
    return bm_end();
#else
    return "no bus master into the memory (DPI-1L)";
#endif
}

// The cards run now: one reset of SAPI, so that ECMON starts with them (it may have run a few ms before the WAIT;
// /RTL gives one short /RES about 20 ms after its edge, the 20 uF of the JPR-1V).
static void cold_reset(uint32_t t0) {
#if !defined(DPI_BOARD_DPI1)
    if (dpi_bus_wait_held()) {      // the gate: the cards checked from the WAIT, then the reset as before
        for (int i = 0; i < 500 && !dpi_bus_sapi_running(); i++) sleep_ms(1);
        const char *g = bench_check_gate();
        config_log("cold start: start gate: %s", g ? g : "the emulated cards checked before the Z80 ran");
    }
    devio_rdy_to_pio();             // RDY to the PIO in any case (cold_timeout may have released the WAIT meanwhile)
#endif
    uint32_t held_ms = (time_us_32() - t0) / 1000u;
    if (!dpi_bus_sapi_running()) {
        config_log("cold start: SAPI does not run, no reset (WAIT held %lu ms)", (unsigned long)held_ms);
        return;
    }
    const char *menu = ecmon_menu();
    sapi_reset_pulse();
    config_log("cold start: SAPI held in WAIT %lu ms%s until the cards ran, then reset; ECMON menu: %s",
               (unsigned long)held_ms, held_ms >= DPI_COLD_WAIT_MS ? " (released at the limit)" : "",
               menu ? menu : "signature cleared");
}

// SAPI switched on while the DPI runs (dpi_bus.h): the Z80 waits in its first fetch until SAPI counts as running
// (200 ms after the power-on reset), then the ECMON signature goes and the Z80 with it. No reset: the cards run.
#define POWER_ON_LIMIT_US 3000000u
static void power_on_poll(void) {
    if (!dpi_bus_power_on_held()) return;
    uint32_t held = time_us_32() - dpi_bus_power_on_us();
    bool running = dpi_bus_sapi_running();
    if (!running && held < POWER_ON_LIMIT_US) return;
    if (!running) {
        dpi_bus_power_on_release();
        config_log("SAPI switched on: not out of reset within 3 s, WAIT released");
        return;
    }
#if defined(DPI_BOARD_DPI1)
    dpi_bus_power_on_release();
    const char *menu = ecmon_menu();
    config_log("SAPI switched on: held in WAIT %lu ms; ECMON menu: %s", (unsigned long)(held / 1000u),
               menu ? menu : "signature cleared");
#else
    const char *g = bench_check_gate();     // releases the WAIT itself
    config_log("SAPI switched on: held in WAIT %lu ms; start gate: %s", (unsigned long)(held / 1000u),
               g ? g : "the emulated cards checked before the Z80 ran");
#endif
}

int main(void) {
    stackmon_paint();               // first: the free stack gets a pattern ('dpi' in expert mode shows the depth)
    pool_init();                    // the RAM above the heap: pages for the cards and the RAM disk cache (pool.h)
    dpi_bus_init_passive();         // bus pins first: inputs, no pulls
    bool bus = board_check();       // the board the firmware is for? If not, nothing below touches the bus (board.h)
    if (bus) dpi_bus_init_board();  // DPI-1: gates closed, the latch U9 cleared at once (it survives a Pico reset)
    bool cold = bus && board_cold_start();
    if (cold) {                     // SAPI was switched on with us: the Z80 waits until the cards run (dpi_bus.h)
        dpi_bus_hold_wait(true);
        add_alarm_in_ms(DPI_COLD_WAIT_MS, cold_timeout, NULL, true);
    }
    uint32_t cold_t0 = time_us_32();
    dpi_clock_init(DPI_SYS_KHZ_DEFAULT);   // 250 MHz: core 1 answers within one wait state (before the SD card)
    if (bus) dpi_bus_monitor_start();   // without it SAPI never counts as running: no bus master, no /RTL
    stdio_init_all();

    bool sd = sd_mount();           // core 0 owns FatFs from now on
    config_load(sd);                // /DPI/DPI.INI into dpi_config (defaults without the SD card)
    if (sd) {
        char v[16];
        if (config_get("sd", "spi_mhz", v, sizeof(v))) sd_health_spi_mhz(strtof(v, NULL));
        sd_health_init();           // SD errors count from now on (sdhealth.h)
    }
    if (!bus) {
        config_problem("wrong board: this firmware is for the " DPI_BOARD_NAME ", the pins say otherwise (%06lX); "
                       "the bus is left alone", (unsigned long)board_check_pins());
    }
    systime_init();                 // the AON timer and the time zone of [time], before the Repository API
    netgame_config(dpi_config.relay_host, dpi_config.relay_port, dpi_config.relay_ws);
    net_set_default(dpi_config.tcp_ip, dpi_config.tcp_port);
    wifi_init();                    // CYW43 takes its PIO state machine before devio looks for a free PIO block
    if (bus) {
        devio_init();
        devio_set_cycle_hook(commands_cycle);
        if (dpi_config.repo_enable) {
            cards_bench();          // DPI.INI [bench]: the physical cards, before anything takes ports
            devio_card("Repository");
            repo_init(dpi_config.repo_port);    // Repository API, B0h/B1h by default
            cards_port_check("Repository API");
        }
        cards_init();               // emulated cards configured in DPI.INI (DPP-1, IDE-1, PMD32-SD)
        printer_init();             // the printer LST: on the JPR port, DPI.INI [printer]
        warm_restore();             // after a restart of the DPI: the cards as SAPI left them (warm.h)
#if !defined(DPI_BOARD_DPI1)
        devio_keep_wait(cold);      // the start gate takes the WAIT of the cold start (benchcheck.h)
#endif
        devio_start();              // core 1; a WAIT held since the start goes to the PIO here, released
        if (cold) cold_reset(cold_t0);
#if defined(DPI_BOARD_DPI1)
        dpi_bus_power_on_watch(dpi_config.ecmon_menu);  // SAPI switched on later: hold it and clear the signature
#else
        dpi_bus_power_on_watch(true);   // SAPI switched on later: hold it, the start gate checks the cards
#endif
    }
    commands_init(sd);              // the console: its commands, DPI.INI [console] color
    telnet_init();                  // the console over telnet, DPI.INI [console] telnet
    web_api_init();                 // the web page, DPI.INI [web]
    if (sd) {
        wifi_auto();                // connect in the background with the SD card settings
    }

    while (true) {
        uint32_t t = time_us_32();
        repo_service();             // SD card work of the Repository API
        t = loop_mark(0, t);
        wifi_poll();                // Wi-Fi state, retry after a failed connection
        vsys_poll();                // VSYS once a second (vsys.h)
        if (bus) warm_poll();       // the state of the cards, for the next start (warm.h)
        ntp_poll();                 // NTP once Wi-Fi is up, then every hour
        t = loop_mark(1, t);
        netgame_poll();             // NET: ends a pending CREATE/JOIN, 10 s timeout
        t = loop_mark(2, t);
        usb_poll();                 // USB disk: the card comes back after Eject or when USB is unplugged
        sd_health_service();        // SD card: a recovery after errors
        t = loop_mark(3, t);
        cards_poll();               // PMD32-SD protocol (timeouts in ms), IDE sectors, RAM disk
        if (bus) printer_poll();    // print jobs into /PRINT
        t = loop_mark(4, t);
        static bool was_running;
        bool running = dpi_bus_sapi_running();
        if (was_running && !running) {
            netgame_reset();        // SAPI reset or switched off: leave the NET room (no player is left in it)
            cards_reset();          // /RES resets the 8255 of the cards
            config_log("SAPI stopped (reset or switched off): the emulated cards reset");
        }
        if (!was_running && running) bench_check_request();     // SAPI on: the cards in the rack may have changed
        if (bus) power_on_poll();   // SAPI switched on while we run: the ECMON signature, then the Z80 goes on
#if defined(DPI_BOARD_DPI1)
        if (bus) sapimem_ram1v_poll(running);   // the RAM-1V emulated: is the card in the rack too?
#endif
        if (bus) bench_check_poll();    // [bench] against the rack, 2 s after SAPI runs (benchcheck.h)
        if (bus) benchtest_poll();      // 'bench test': the next piece (benchtest.h)
        if (bus) debug_poll();          // the debugger: a breakpoint reached, SAPI reset (debug.h)
        if (bus) commands_led_poll();   // the LED of the DPI-1 ([bus] led)
        if (bus) button_poll();         // the button SW2 of the DPI-1
        notice_poll();                  // a message on the screen of SAPI goes after its time
        was_running = running;
        if (bus && devio_watchdog()) {
            printf("\n[devio] core 1 did not answer for 50 ms: the watchdog answered FFh\n");
        }
        if (repo_take_boot_request() && dpi_bus_sapi_running()) {
            printf("\n[repo] BOOT: resetting SAPI\n");
            sapi_reset_pulse();
        }
        t = loop_mark(5, t);
        shell_poll();
        commands_poll();            // 'dpi restart' after its answer went out
        pool_poll();                // the heap could not give: into LOG.TXT once
        telnet_poll();
        web_poll();
        serline_tap_poll();         // the DPI's own terminal: its page of RAM back when unused
        loop_mark(6, t);
        static bool told;
        if (!told && !sd) {
            told = true;
            printf("\n[repo] no SD card: file commands will fail\n");
        }
    }
}
