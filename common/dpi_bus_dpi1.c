// DPI-1 bus: passive configuration, the idle state, status register U6, control latch U9, the /RES monitor, /RTL,
// the LED, decoded print (dpi_bus_dpi1.h; docs/dpi1.md, step 2)
//
// PB0-7 belongs to whoever has opened one gate (~OE_*) or drives it. The sniffer (sniffer_dpi1.c) owns the gates
// GP8-11; the accesses here borrow PB from it between two cycles (sniffer_pb_take), short, with interrupts off, all
// from core 0 (the timer of the monitor too). A Z80 cycle that falls into such an access is not seen.
//
// Without +5 V (card outside SAPI, USB only) U7-U12 are unpowered: a 1 on PB then pushes a little current into
// them through their input diodes. Our accesses last a fraction of a microsecond, which does not matter.

#include <stdio.h>
#include "pico/stdlib.h"
#include "hardware/gpio.h"
#include "hardware/sync.h"
#include "dpi_bus.h"
#include "board.h"
#include "sniffer.h"
#include "dpi_cyc.h"

#define PB_MASK     (0xFFu << DPI_PIN_PB0)
#define GATES_HIGH  ((1u << DPI_PIN_OE_AL) | (1u << DPI_PIN_OE_AH) | (1u << DPI_PIN_OE_D) | (1u << DPI_PIN_DIR_D) | \
                     (1u << DPI_PIN_OE_ST))
#define CLOCKS_LOW  ((1u << DPI_PIN_WAIT) | (1u << DPI_PIN_CLK_AL) | (1u << DPI_PIN_CLK_AH) | (1u << DPI_PIN_CLK_CTL))
#define STROBES     ((1u << DPI_PIN_MR) | (1u << DPI_PIN_MW) | (1u << DPI_PIN_IOR) | (1u << DPI_PIN_IOW))

// 25 cycles = 100 ns at 250 MHz: a gate of the 74LVC245 opens in under 10 ns, the HCT273 wants 25 ns of setup and
// a clock pulse of 20 ns; the slow pads (slew rate) take some more
#define SETTLE_CYCLES 25u

static volatile bool idle;          // dpi_bus_init_board() done: the gates and clocks are outputs
static uint8_t latch;               // what U9 holds (written last)

void dpi_bus_init_passive(void) {
    for (uint pin = 0; pin < DPI_PIN_COUNT; pin++) {
        // as on the DPI-1L: pad settings first, no pulls (after reset every pad has its pull-down on), Schmitt on
        gpio_disable_pulls(pin);
        gpio_set_input_hysteresis_enabled(pin, true);
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_SLOW);
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_4MA);
        gpio_init(pin);             // input, output value 0, SIO; removes the pad isolation
    }
    idle = false;
}

void dpi_bus_init_board(void) {
    if (!board_ok()) return;
    // the gates and clocks at the level their resistors hold them anyway: nothing changes on the board
    gpio_put_masked(GATES_HIGH | CLOCKS_LOW, GATES_HIGH);
    gpio_set_dir_out_masked(GATES_HIGH | CLOCKS_LOW);
    idle = true;
    dpi1_latch_write(0);            // U9 may still hold MASTER, /HOLD ... from before a reset of the Pico
}

// Is the status register really there? PB floats (no pulls) and keeps the last level for a while, so a read of U6
// that nobody drives would still give a value. Charge PB to 'pre' first (all gates closed), release it, then read:
// if U6 drives, the result does not depend on 'pre'.
static uint8_t __not_in_flash_func(status_after)(uint8_t pre) {
    uint32_t s = save_and_disable_interrupts();
    if (!sniffer_pb_take()) {
        restore_interrupts(s);
        return 0xFFu;
    }
    gpio_put_masked(PB_MASK, (uint32_t)pre << DPI_PIN_PB0);
    gpio_set_dir_out_masked(PB_MASK);
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    gpio_set_dir_in_masked(PB_MASK);
    gpio_put_masked(PB_MASK, 0);
    gpio_put(DPI_PIN_OE_ST, 0);
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    uint32_t in = gpio_get_all();
    gpio_put(DPI_PIN_OE_ST, 1);
    sniffer_pb_give();
    restore_interrupts(s);
    return (uint8_t)(in >> DPI_PIN_PB0);
}

static volatile uint8_t status_fresh = 0xFFu;   // U6 as read last from the pins, and when (dpi1_status_recent)
static volatile uint32_t status_us;

uint8_t __not_in_flash_func(dpi1_status)(void) {
    static uint8_t last = 0xFFu;
    if (!idle) return 0xFFu;
    if (dpi1_bus_started()) {
        // devio1 keeps U6 open while it waits for a cycle: read it from the pins, the Z80 does not stop. A cycle
        // lasts ~1 us; if the bus stays busy for 10 us (the Z80 waits for core 1), the last value.
        for (int i = 0; i < 100; i++) {
            int st = dpi1_status_sample();
            if (st >= 0) {
                status_fresh = last = (uint8_t)st;
                status_us = time_us_32();
                return last;
            }
            busy_wait_at_least_cycles(25);
        }
        return last;
    }
    // before the port framework runs: the SIO opens U6 itself
    uint32_t s = save_and_disable_interrupts();
    if (!sniffer_pb_take()) {           // the Z80 waits for core 1 (repository): the last value read
        restore_interrupts(s);
        return last;
    }
    last = dpi1_status_raw();
    sniffer_pb_give();
    restore_interrupts(s);
    return last;
}

bool dpi1_status_recent(uint8_t *s, uint32_t max_age_us) {
    uint32_t at = status_us;
    *s = status_fresh;
    return at && time_us_32() - at <= max_age_us;
}

uint8_t __not_in_flash_func(dpi1_status_raw)(void) {
    gpio_put(DPI_PIN_OE_ST, 0);         // PB, ~OE_ST are the SIO's, every other gate is closed
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    uint32_t in = gpio_get_all();
    gpio_put(DPI_PIN_OE_ST, 1);
    return (uint8_t)(in >> DPI_PIN_PB0);
}

void __not_in_flash_func(dpi1_latch_raw)(uint8_t value) {
    gpio_put_masked(PB_MASK, (uint32_t)value << DPI_PIN_PB0);   // every gate is closed: PB is ours
    gpio_set_dir_out_masked(PB_MASK);
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    gpio_put(DPI_PIN_CLK_CTL, 1);                               // U9 takes PB on this rising edge
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    gpio_put(DPI_PIN_CLK_CTL, 0);
    busy_wait_at_least_cycles(SETTLE_CYCLES);
    gpio_set_dir_in_masked(PB_MASK);
    gpio_put_masked(PB_MASK, 0);
    latch = value;
}

void __not_in_flash_func(dpi1_latch_write)(uint8_t value) {
    if (!idle) return;
    uint32_t s, t0 = time_us_32();
    while (true) {                      // PB may be busy while the Z80 waits for core 1: try again, up to 100 ms
        s = save_and_disable_interrupts();
        if (sniffer_pb_take()) break;
        restore_interrupts(s);
        if (time_us_32() - t0 > 100000u) return;
        busy_wait_us(20);
    }
    dpi1_latch_raw(value);
    sniffer_pb_give();
    restore_interrupts(s);
}

bool __not_in_flash_func(dpi1_latch_write_try)(uint8_t value) {
    if (!idle) return false;
    uint32_t s = save_and_disable_interrupts();
    if (!sniffer_pb_take()) {
        restore_interrupts(s);
        return false;
    }
    dpi1_latch_raw(value);
    sniffer_pb_give();
    restore_interrupts(s);
    return true;
}

uint8_t dpi1_latch(void) {
    return latch;
}

uint32_t dpi_bus_read(void) {
    return gpio_get_all() & DPI_BUS_MASK;
}

// ---- the monitor: is SAPI running ----

#define RUNNING_STABLE_US 200000

static repeating_timer_t monitor_timer;
static volatile bool monitor_on;
volatile bool dpi1_alive;
static volatile bool ok;                // the condition held at the last sample ...
static volatile uint32_t ok_since_us;   // ... continuously since then
static volatile bool stable;            // ... for RUNNING_STABLE_US: latched, the 32-bit difference wraps after 71 min
static volatile dpi_res_listener_t res_listener;
static bool res_was;

static volatile bool wait_held;        // cold start (dpi_bus_hold_wait)
static volatile bool pon_watch, pon_held, pon_res;     // pon_res: /RES low seen while held (the power-on reset)
static bool pon_long;                  // held because of a long /RES (DPI_PON_RES_MS), not of the strobes
static volatile uint32_t pon_us;
static uint32_t off_ms;                 // how long the bus has been without power
#define MONITOR_BAD_MS 3                // samples (ms) in a row before "not running" counts
static uint8_t bad_run, glitch_status;  // bad samples in a row; U6 at the first of them
static bool bad_power;                  // ... and why: the strobes all low (else /RES low)
static volatile uint32_t glitch_power, glitch_res;     // single bad samples, not believed

// The bad states that were believed (MONITOR_BAD_MS or more in a row; 2026-10-21: one at 17:56 reset the cards
// although SAPI ran on): when, how long, why, U6 and the strobes at the first sample, read fresh or not
#define MON_EVENTS 8
typedef struct {
    uint32_t at_ms, ms;
    uint8_t status, strobes;
    bool power, fresh;
} mon_event_t;
static mon_event_t events[MON_EVENTS];
static uint32_t n_events;
static uint8_t first_strobes;
static bool first_fresh;
static uint32_t bad_ms_total;           // the length of the bad state being counted (bad_run stops at 255)

void dpi1_monitor_print(void) {
    printf("monitor: bad samples not believed (fewer than %u ms in a row): %lu 'no power', %lu '/RES low' "
           "(the last U6 %02X)\n", MONITOR_BAD_MS, (unsigned long)glitch_power, (unsigned long)glitch_res,
           glitch_status);
    uint32_t now = to_ms_since_boot(get_absolute_time());
    printf("believed (%u ms or more): %lu\n", MONITOR_BAD_MS, (unsigned long)n_events);
    for (uint32_t i = n_events > MON_EVENTS ? n_events - MON_EVENTS : 0; i < n_events; i++) {
        const mon_event_t *e = &events[i % MON_EVENTS];
        printf("  %lu s ago (up %lu s): %lu ms '%s', U6 %02X%s, strobes %X\n", (unsigned long)((now - e->at_ms) / 1000u),
               (unsigned long)(e->at_ms / 1000u), (unsigned long)e->ms, e->power ? "no power" : "/RES low", e->status,
               e->fresh ? "" : " (old: the bus was busy)", e->strobes);
    }
}

static bool monitor_callback(repeating_timer_t *t) {
    (void)t;
    bool strobes_all_low = (gpio_get_all() & STROBES) == 0;    // the bus without power (U4 reads 0 V)
    if (pon_held && time_us_32() - pon_us > DPI_PON_LIMIT_US) dpi_bus_power_on_release();  // whatever the loop does
    if (strobes_all_low) {
        if (off_ms < DPI_POWER_OFF_MS) off_ms++;
        if (pon_held && pon_long && off_ms >= MONITOR_BAD_MS) dpi_bus_power_on_release();     // a power-off came
                                                                   // after (believed): the strobes take it
    } else {
        if (off_ms >= DPI_POWER_OFF_MS && pon_watch && !pon_held && !wait_held) {
            gpio_set_outover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);     // 1 = RDY low (74LS05), whatever the PIO says
            gpio_set_oeover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);
            pon_us = time_us_32();
            pon_res = false;
            pon_long = false;
            pon_held = true;
        }
        off_ms = 0;
    }
    // without power the sniffer hangs in a cycle (the strobes stay low): no status read then, it would cut it off
    // every ms
    uint8_t st = strobes_all_low ? 0 : dpi1_status();
    bool good = !strobes_all_low && (st & DPI1_S_RES) != 0;
    if (pon_held && !strobes_all_low && !(st & DPI1_S_RES)) pon_res = true;
    static uint32_t res_low_ms, res_good;   // /RES low with power, ms in a row (DPI_PON_RES_MS); good ones after
    static bool res_fired;                  // this low /RES has had its power-on hold (once, dpi_bus.h)
    if (!strobes_all_low && !(st & DPI1_S_RES)) {
        res_good = 0;
        if (res_low_ms < DPI_PON_RES_MS) res_low_ms++;
        if (res_low_ms == DPI_PON_RES_MS && !res_fired && pon_watch && !pon_held && !wait_held) {
            gpio_set_outover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);     // a power-on reset: hold as at a power-on
            gpio_set_oeover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);
            pon_us = time_us_32();
            pon_res = true;
            pon_long = true;
            pon_held = true;
            res_fired = true;
        }
    } else if (++res_good >= MONITOR_BAD_MS) {  // one good sample is not believed either
        res_low_ms = 0;
        res_fired = false;
    }
    // One sample saying "no power" or "/RES low" is not believed, MONITOR_BAD_MS of them in a row are (2026-10-21:
    // about once an hour one such sample made the main loop reset the cards, the 8255 of the DPP-1 fell back to
    // mode 0 and CP/M hung in its next access to the PMD32-SD; docs/mereni.md). A power cut and a reset last far
    // longer; the short /RES pulse after /RTL comes from core 1 at once, as before.
    if (good) {
        if (bad_run && bad_run < MONITOR_BAD_MS) {
            if (bad_power) glitch_power++;
            else glitch_res++;
        }
        if (bad_run >= MONITOR_BAD_MS) {                // the end of a believed one: its length
            events[(n_events - 1) % MON_EVENTS].ms = bad_ms_total;
        }
        bad_run = 0;
    } else {
        if (!bad_run) {
            bad_power = strobes_all_low;
            if (!strobes_all_low) glitch_status = st;
            first_strobes = (uint8_t)((gpio_get_all() & STROBES) >> DPI_PIN_MR);
            first_fresh = strobes_all_low || time_us_32() - status_us < 50u;  // read now, not the last value
            bad_ms_total = 0;
        }
        bad_ms_total++;
        if (bad_run < 255) bad_run++;
        if (bad_run == MONITOR_BAD_MS) {                // believed from now on: note it
            mon_event_t *e = &events[n_events % MON_EVENTS];
            e->at_ms = to_ms_since_boot(get_absolute_time());
            e->ms = 0;
            e->status = bad_power ? 0 : glitch_status;
            e->strobes = first_strobes;
            e->power = bad_power;
            e->fresh = first_fresh;
            n_events++;
        }
    }
    bool res = good || (ok && bad_run < MONITOR_BAD_MS);
    if (dpi1_res_seen()) res = false;   // core 1 saw the short /RES pulse (reset through /RTL) since the last ms
    bool now_ok = res;
    if (now_ok && !ok) ok_since_us = time_us_32();
    if (!now_ok) stable = false;
    else if (!stable && time_us_32() - ok_since_us >= RUNNING_STABLE_US) stable = true;
    ok = now_ok;
    dpi1_alive = now_ok;
    if (res != res_was) {
        res_was = res;
        dpi_res_listener_t l = res_listener;
        if (l) l(res);
    }
    return true;
}

void dpi_bus_monitor_start(void) {
    if (!monitor_on && idle) {
        monitor_on = add_repeating_timer_ms(1, monitor_callback, NULL, &monitor_timer);
    }
}

void dpi_bus_set_res_listener(dpi_res_listener_t listener) {
    res_listener = listener;
}

bool dpi_bus_out_of_reset(uint32_t us) {     // 'stable' first: no wrap of the difference after 71.6 min
    return monitor_on && ok && (stable || time_us_32() - ok_since_us >= us);
}

bool dpi_bus_power_on_reset_seen(void) {
    return pon_held && pon_res;
}

bool dpi_bus_sapi_running(void) {
    return monitor_on && ok && stable;
}

// ---- outputs through the latch ----

static void latch_bit(uint8_t bit, bool on) {
    dpi1_latch_write((uint8_t)(on ? (latch | bit) : (latch & ~bit)));
}

void dpi_bus_hold_wait(bool on) {
    if (!board_ok() || !idle) return;
    gpio_put(DPI_PIN_WAIT, on);         // a SIO output since dpi_bus_init_board: 1 = RDY low (74LS05)
    wait_held = on;
}

bool dpi_bus_wait_held(void) {
    return wait_held;
}

void dpi_bus_power_on_watch(bool on) {
    pon_watch = on && board_ok() && idle;
}

bool dpi_bus_power_on_held(void) {
    return pon_held;
}

uint32_t dpi_bus_power_on_us(void) {
    return pon_us;
}

void dpi_bus_power_on_release(void) {
    gpio_set_outover(DPI_PIN_WAIT, GPIO_OVERRIDE_NORMAL);   // the PIO drives it again (0 = RDY released)
    gpio_set_oeover(DPI_PIN_WAIT, GPIO_OVERRIDE_NORMAL);
    pon_held = false;
}

void dpi_bus_wait_release(void) {
    if (pon_held) dpi_bus_power_on_release();
    if (wait_held) dpi_bus_hold_wait(false);
}

void dpi_bus_rtl(bool low) {
    if (!board_ok()) return;
    latch_bit(DPI1_L_RTL, low);
}

bool dpi_bus_led(bool on) {     // one try: the main loop asks again (commands_led_poll), no 100 ms of waiting
    if (!board_ok()) return false;
    return dpi1_latch_write_try((uint8_t)(on ? (latch | DPI1_L_LED) : (latch & ~DPI1_L_LED)));
}

bool dpi_bus_nmi(void) {
    if (!board_ok()) return false;
    latch_bit(DPI1_L_INT1, true);       // /INT1 low: the Z80 /NMI is edge triggered, the falling edge counts
    busy_wait_us(2);
    latch_bit(DPI1_L_INT1, false);
    return true;
}

bool dpi_bus_nmi_hold(bool low) {
    if (!board_ok()) return false;
    latch_bit(DPI1_L_INT1, low);
    return true;
}

int dpi_bus_int0(uint32_t timeout_us) {
    if (!board_ok()) return -2;
    latch_bit(DPI1_L_INT0, true);       // /INT0 low: level triggered, the Z80 takes it after an instruction (EI)
    uint32_t t0 = time_us_32(), t = 0;
    bool seen = false;
    while (!(seen = !gpio_get(DPI_PIN_INTA)) && (t = time_us_32() - t0) < timeout_us) {
    }
    latch_bit(DPI1_L_INT0, false);
    if (!seen) return -1;
    t0 = time_us_32();
    while (!gpio_get(DPI_PIN_INTA) && time_us_32() - t0 < 100u) {
    }
    return (int)t;
}

// IM 2: /INT0 and the vector in the INTA cycle (sniffer_dpi1.c: dpi1_inta_answer). The latch is written and /INTA
// watched with the interrupts off in one go: while PB is taken the Z80 is held by WAIT, and once it goes on it may
// answer within a microsecond.
int __not_in_flash_func(dpi_bus_int0_vector)(uint32_t timeout_us, int vector) {     // in RAM: see below
    if (vector < 0) return dpi_bus_int0(timeout_us);
    if (!board_ok()) return -2;
    if (!dpi1_inta_ready()) return -3;
    uint32_t s, t0 = time_us_32();
    while (true) {
        s = save_and_disable_interrupts();
        if (sniffer_pb_take()) break;
        restore_interrupts(s);
        if (time_us_32() - t0 > 100000u) return -3;
        busy_wait_us(20);
    }
    dpi1_latch_raw((uint8_t)(latch | DPI1_L_INT0));      // /INT0 low
    sniffer_pb_give();
    // From here to the watch of /INTA nothing may come from the flash: once PB is given back the Z80 goes on and may
    // answer within a microsecond, an XIP cache miss takes longer (2026-10-19: the first of each 'bus int0 100 40'
    // got the empty bus as its vector while this function was in the flash).
    uint32_t cyc = 0;
    bool late = false;
    bool ok = dpi1_inta_answer((uint8_t)vector, timeout_us * DPI_CYC_PER_US, &cyc, &late);
    restore_interrupts(s);
    latch_bit(DPI1_L_INT0, false);
    if (!ok) return -1;
    return late ? -4 : (int)(cyc / DPI_CYC_PER_US);
}

// ---- print ----

static inline unsigned bit(uint32_t v, uint n) {
    return (v >> n) & 1u;
}

void dpi_bus_print(uint32_t pins) {
    printf("PB=%02X ~OE_AL=%u ~OE_AH=%u ~OE_D=%u DIR_D=%u /MR=%u /MW=%u /IOR=%u /IOW=%u /M1=%u /INTA=%u WAIT=%u "
           "CLK_AL=%u CLK_AH=%u CLK_CTL=%u ~OE_ST=%u  (raw %06lX)\n",
           (unsigned)((pins >> DPI_PIN_PB0) & 0xFFu), bit(pins, DPI_PIN_OE_AL), bit(pins, DPI_PIN_OE_AH),
           bit(pins, DPI_PIN_OE_D), bit(pins, DPI_PIN_DIR_D), bit(pins, DPI_PIN_MR), bit(pins, DPI_PIN_MW),
           bit(pins, DPI_PIN_IOR), bit(pins, DPI_PIN_IOW), bit(pins, DPI_PIN_M1), bit(pins, DPI_PIN_INTA),
           bit(pins, DPI_PIN_WAIT), bit(pins, DPI_PIN_CLK_AL), bit(pins, DPI_PIN_CLK_AH), bit(pins, DPI_PIN_CLK_CTL),
           bit(pins, DPI_PIN_OE_ST), (unsigned long)pins);
    if (!idle) {
        printf("status U6, latch U9: not touched (board check)\n");
        return;
    }
    uint8_t s = dpi1_status();
    printf("status U6 %02X: /RES=%u /HLDA=%u /AEN=%u MAP1=%u MAP2=%u ~BTN=%u CFG1=%u CFG2=%u\n", s, bit(s, 0),
           bit(s, 1), bit(s, 2), bit(s, 3), bit(s, 4), bit(s, 5), bit(s, 6), bit(s, 7));
    uint8_t s0 = status_after(0x00), s1 = status_after(0xFF);
    printf("U6 drives PB: %s (PB charged to 00: %02X, to FF: %02X)\n",
           s0 == s1 ? "yes" : "NO, PB floats", s0, s1);
    uint8_t l = latch;
    printf("latch U9 %02X (as written): MASTER=%u HOLD=%u RTL=%u INT0=%u INT1=%u MAP1=%u MAP2=%u LED=%u\n", l,
           bit(l, 0), bit(l, 1), bit(l, 2), bit(l, 3), bit(l, 4), bit(l, 5), bit(l, 6), bit(l, 7));
}

int dpi_bus_padtest(void) {
    printf("padtest: DPI-1L only\n");
    return 0;
}
