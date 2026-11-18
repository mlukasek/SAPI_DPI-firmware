// DPI-1L bus pins: passive configuration, the /RES monitor, /RTL, decoded print, short circuit test

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "dpi_bus.h"
#include "board.h"

static const char *const pin_names[DPI_PIN_COUNT] = {
    "D0", "D1", "D2", "D3", "D4", "D5", "D6", "D7",
    "A0", "A1", "A2", "A3", "A4", "A5", "A6", "A7",
    "/IOR", "/IOW", "RDY", "/INT0|/HOLD", "/INTA|/HLDA", "/RES", "/RTL",
};

void dpi_bus_init_passive(void) {
    for (uint pin = 0; pin < DPI_PIN_COUNT; pin++) {
        // Pad settings first, while the pad is still isolated after reset:
        // after reset every pad has its pull-down enabled; we want no pulls at all on the bus.
        gpio_disable_pulls(pin);
        gpio_set_input_hysteresis_enabled(pin, true);   // Schmitt trigger, cleaner edges from TTL
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_SLOW);    // only matters once we drive the pin
        // open-drain lines pull against pull-ups (1k RDY and /INT0|/HOLD, 10k + 20 uF behind /RTL):
        // strongest drive for a low VOL (navrh.md rule 5); data pins get 8 mA in later steps
        bool open_drain = (pin == DPI_PIN_RDY || pin == DPI_PIN_INT_HOLD || pin == DPI_PIN_RTL);
        gpio_set_drive_strength(pin, open_drain ? GPIO_DRIVE_STRENGTH_12MA : GPIO_DRIVE_STRENGTH_2MA);

        // gpio_init(): direction = input, output value = 0, function = SIO (software controlled).
        // gpio_set_function() inside it also enables the input buffer and removes the pad isolation.
        gpio_init(pin);
    }
}

uint32_t dpi_bus_read(void) {
    // One read of the SIO GPIO_IN register gives all pins at the same moment.
    return gpio_get_all() & DPI_BUS_MASK;
}

#define RUNNING_STABLE_US 200000

static repeating_timer_t monitor_timer;
static volatile bool monitor_on;
static volatile uint32_t ok_since_us;       // 0 = condition not met at the last check
static volatile bool stable;                // met for RUNNING_STABLE_US: latched, the 32-bit difference wraps after 71 min

static inline bool __not_in_flash_func(running_now)(void) {
    uint32_t pins = gpio_get_all();
    bool res_high = (pins >> DPI_PIN_RES) & 1u;
    bool powered = ((pins >> DPI_PIN_INT_HOLD) & 1u) || ((pins >> DPI_PIN_RDY) & 1u);   // 1k pull-ups alive
    bool strobes_both_low = !((pins >> DPI_PIN_IOR) & 1u) && !((pins >> DPI_PIN_IOW) & 1u);
    return res_high && powered && !strobes_both_low;
}

static volatile bool wait_held;
static volatile bool pon_watch, pon_held;
static volatile uint32_t pon_us;
static uint32_t off_ms;                 // how long the bus has been without power (dpi_bus.h)
static uint32_t pon_wait_ms;            // power back: ms waiting for the power-on reset, 0 = not waiting
#define PON_RES_MS 10u                  // /RES floats high ~1 ms at power-on, then the reset holds it 289 ms

static bool monitor_callback(repeating_timer_t *t) {
    (void)t;
    uint32_t pins = gpio_get_all();
    bool lines_low = !((pins >> DPI_PIN_INT_HOLD) & 1u) && !((pins >> DPI_PIN_RDY) & 1u);    // 1k pull-ups dead
    if (pon_held && time_us_32() - pon_us > DPI_PON_LIMIT_US) dpi_bus_power_on_release();  // whatever the loop does
    if (lines_low) {
        if (!pon_held && !wait_held && off_ms < DPI_POWER_OFF_MS) off_ms++;
    } else {
        if (off_ms >= DPI_POWER_OFF_MS && pon_watch && !pon_held && !wait_held) pon_wait_ms = 1;
        off_ms = 0;
    }
    static uint32_t res_low_ms, res_good;   // /RES low with power, ms in a row (DPI_PON_RES_MS); good ones after
    static bool res_fired;                  // this low /RES has had its power-on watch (once, dpi_bus.h)
    if (!lines_low && !((pins >> DPI_PIN_RES) & 1u)) {
        res_good = 0;
        if (res_low_ms < DPI_PON_RES_MS) res_low_ms++;
        if (res_low_ms == DPI_PON_RES_MS && !res_fired && pon_watch && !pon_held && !wait_held) {
            pon_wait_ms = 1;                // below
            res_fired = true;
        }
    } else if (++res_good >= 3u) {     // one good sample is not believed (as the DPI-1 monitor)
        res_low_ms = 0;
        res_fired = false;
    }
    if (pon_wait_ms) {                  // a power-on only with its reset: else a long WAIT with GP19 low (/INT0)
        if (!((pins >> DPI_PIN_RES) & 1u)) {
            gpio_set_outover(DPI_PIN_RDY, GPIO_OVERRIDE_LOW);     // RDY low whatever the PIO does
            gpio_set_oeover(DPI_PIN_RDY, GPIO_OVERRIDE_HIGH);
            pon_us = time_us_32();
            pon_held = true;
            pon_wait_ms = 0;
        } else if (++pon_wait_ms > PON_RES_MS) {
            pon_wait_ms = 0;
        }
    }
    if (running_now()) {
        uint32_t since = ok_since_us;
        if (since == 0) {
            uint32_t us = time_us_32();
            ok_since_us = us ? us : 1u;         // never 0 while valid (not us | 1u: ahead of the clock, wraps)
        } else if (!stable && time_us_32() - since >= RUNNING_STABLE_US) {
            stable = true;
            if (ok_since_us != since) stable = false;   // a /RES edge came in between
        }
    } else {
        ok_since_us = 0;
        stable = false;
    }
    return true;                            // keep repeating
}

static volatile dpi_res_listener_t res_listener;

// GPIO interrupt on both edges of /RES: a falling edge cancels "running" at once, even a short bounce
static void res_irq_callback(uint gpio, uint32_t events) {
    if (gpio != DPI_PIN_RES) {
        return;
    }
    if (events & GPIO_IRQ_EDGE_FALL) {
        ok_since_us = 0;
        stable = false;
    }
    dpi_res_listener_t l = res_listener;
    if (l) {
        l(gpio_get(DPI_PIN_RES));
    }
}

void dpi_bus_monitor_start(void) {
    if (!monitor_on) {
        gpio_set_irq_enabled_with_callback(DPI_PIN_RES, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true,
                                           res_irq_callback);
        monitor_on = add_repeating_timer_ms(1, monitor_callback, NULL, &monitor_timer);
    }
}

void dpi_bus_set_res_listener(dpi_res_listener_t listener) {
    res_listener = listener;
}

bool dpi_bus_out_of_reset(uint32_t us) {     // 'stable' first: no wrap of the difference after 71.6 min
    uint32_t since = ok_since_us;
    return monitor_on && running_now() && since != 0 && (stable || time_us_32() - since >= us);
}

bool dpi_bus_power_on_reset_seen(void) {     // pon_held comes only with the power-on reset (pon_wait_ms)
    return pon_held;
}

bool __not_in_flash_func(dpi_bus_sapi_running)(void) {
    return monitor_on && running_now() && ok_since_us != 0 && stable;
}

void dpi_bus_init_board(void) {
    // nothing: every pin stays a passive input until devio, bm or /RTL needs it
}

void dpi_bus_hold_wait(bool on) {
    if (!board_ok()) return;
    gpio_put(DPI_PIN_RDY, 0);
    gpio_set_dir(DPI_PIN_RDY, on ? GPIO_OUT : GPIO_IN);     // open-drain: output 0 = RDY low
    wait_held = on;
}

bool dpi_bus_wait_held(void) {
    return wait_held;
}

// SAPI switched on while the DPI runs (dpi_bus.h, the start gate since 2026-10-26)
void dpi_bus_power_on_watch(bool on) {
    pon_watch = on && board_ok();
}

bool dpi_bus_power_on_held(void) {
    return pon_held;
}

uint32_t dpi_bus_power_on_us(void) {
    return pon_us;
}

void dpi_bus_power_on_release(void) {
    gpio_set_oeover(DPI_PIN_RDY, GPIO_OVERRIDE_NORMAL);     // the PIO drives it again (released)
    gpio_set_outover(DPI_PIN_RDY, GPIO_OVERRIDE_NORMAL);
    pon_held = false;
}

void __not_in_flash_func(dpi_bus_wait_release)(void) {
    if (pon_held) dpi_bus_power_on_release();
    if (wait_held) dpi_bus_hold_wait(false);   // the SIO lets RDY go (devio_rdy_to_pio hands it to the PIO)
}

void dpi_bus_rtl(bool low) {
    if (!board_ok()) return;                    // not our board: hands off the bus
    gpio_set_dir(DPI_PIN_RTL, low ? GPIO_OUT : GPIO_IN);    // open-drain: output 0 = pulled low
}

bool dpi_bus_led(bool on) {
    (void)on;
    return false;                               // no LED of its own (the Pico LED belongs to the CYW43)
}

bool dpi_bus_nmi(void) {
    return false;                               // /INT1 (NMI) is not on the DPI-1L
}

bool dpi_bus_nmi_hold(bool low) {
    (void)low;
    return false;
}

int dpi_bus_int0(uint32_t timeout_us) {
    (void)timeout_us;
    return -2;                                  // /INT0 only through JP1/JP2 (phase 1, archiv/kroky/08_int)
}

int dpi_bus_int0_vector(uint32_t timeout_us, int vector) {
    (void)timeout_us, (void)vector;
    return -2;
}

static inline unsigned bit(uint32_t pins, uint pin) {
    return (pins >> pin) & 1u;
}

void dpi_bus_print(uint32_t pins) {
    unsigned d = (pins >> DPI_PIN_D0) & 0xFFu;
    unsigned a = (pins >> DPI_PIN_A0) & 0xFFu;
    printf("D=%02X A=%02X /IOR=%u /IOW=%u RDY=%u /INT0|/HOLD=%u /INTA|/HLDA=%u /RES=%u /RTL=%u  (raw %06lX)\n",
           d, a,
           bit(pins, DPI_PIN_IOR), bit(pins, DPI_PIN_IOW), bit(pins, DPI_PIN_RDY),
           bit(pins, DPI_PIN_INT_HOLD), bit(pins, DPI_PIN_INTA_HLDA),
           bit(pins, DPI_PIN_RES), bit(pins, DPI_PIN_RTL),
           (unsigned long)pins);
}

// Short circuit test. ONLY with the card OUTSIDE SAPI!
//
// 1. Every bus pin gets the internal pull-up (~50k to 3.3 V). Nothing else is connected outside SAPI,
//    so every pin must read 1. A pin reading 0 is shorted to GND.
// 2. One pin at a time is actively pulled low (output 0, 2 mA drive, 12 mA on the open-drain pins).
//    - the pin itself must read 0, otherwise it is shorted to 3.3 V (or 5 V)
//    - every other pin must stay 1, a pin reading 0 is shorted to the driven pin
//
// The test also sees through RN1 (100 R is nothing compared to 50k) up to the FRB connector.
// Pull-downs are deliberately not used: our Pico has RP2350 A2 and erratum E9 makes the internal
// pull-down unreliable (the pin can stay at ~2.2 V and read as 1). The pull-up works fine on A2.
int dpi_bus_padtest(void) {
    int problems = 0;

    dpi_bus_init_passive();
    for (uint pin = 0; pin < DPI_PIN_COUNT; pin++) {
        gpio_pull_up(pin);
    }
    sleep_us(200);  // ~50k * ~20 pF = 1 us time constant, 200 us is plenty

    // step 1: all pins must be high
    uint32_t idle = dpi_bus_read();
    uint32_t stuck_low = ~idle & DPI_BUS_MASK;
    for (uint pin = 0; pin < DPI_PIN_COUNT; pin++) {
        if (bit(stuck_low, pin)) {
            printf("  %-12s reads 0 with pull-up: short to GND?\n", pin_names[pin]);
            problems++;
        }
    }

    // step 2: pull one pin low, look at all the others
    for (uint pin = 0; pin < DPI_PIN_COUNT; pin++) {
        if (bit(stuck_low, pin)) {
            continue;   // already reported, would only repeat the same finding
        }

        gpio_set_dir(pin, GPIO_OUT);    // output value is 0 since gpio_init()
        sleep_us(100);
        uint32_t now = dpi_bus_read();
        gpio_set_dir(pin, GPIO_IN);     // release, the pull-up brings it back to 1
        sleep_us(100);

        if (bit(now, pin)) {
            printf("  %-12s cannot be pulled low: short to 3.3 V / 5 V?\n", pin_names[pin]);
            problems++;
        }

        // pins that went low together with 'pin' (ignore the ones low all the time)
        uint32_t followers = ~now & ~stuck_low & DPI_BUS_MASK & ~(1u << pin);
        for (uint other = pin + 1; other < DPI_PIN_COUNT; other++) {   // report each pair only once
            if (bit(followers, other)) {
                printf("  %-12s is shorted to %s\n", pin_names[pin], pin_names[other]);
                problems++;
            }
        }
    }

    dpi_bus_init_passive();     // back to inputs without pulls
    return problems;
}
