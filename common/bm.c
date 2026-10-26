// Bus master: the Pico takes the bus from the Z80 (/HOLD, /HLDA) and runs its own I/O cycles
//
// While /HLDA is low (navrh.md, BM mode): the Z80 floats its buses, JPR-1V's 74LS245 is off and, with JP3 on
// ARB-1C in AEN, the 8282 address buffers too. /IOR, /IOW, /MR, /MW stay high on their 10k pull-ups.
// The Pico then drives A0-A7, /IOR, /IOW, and D0-D7 for writes. A8-A15 float (ZRMD-1/ZRD-1V decode A0-A7 only).
//
// Cycle timing copies a Z80 at 4 MHz (docs/casovani.md: /IOR 608-624 ns):
//   address (and data) -> 100 ns -> strobe low 600 ns -> (read: sample D0-D7 now) -> strobe high -> 60 ns
// The pins are SIO outputs driven from the ARM ("bit-bang"); the delays use the cycle counter (6.67 ns).
// Everything critical runs from RAM (__not_in_flash_func) with interrupts off, see 06_hold.

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/m33.h"
#include "dpi_bus.h"
#include "bm.h"

#define SETUP_NS   100
#define STROBE_NS  600
#define HOLD_NS     60
#define GRANT_TIMEOUT_US 2000

#define DATA_MASK   (0xFFu << DPI_PIN_D0)
#define ADDR_MASK   (0xFFu << DPI_PIN_A0)
#define STROBE_MASK ((1u << DPI_PIN_IOR) | (1u << DPI_PIN_IOW))

static uint32_t cycles_per_us, setup_c, strobe_c, hold_c, timeout_c;
static uint32_t irq_state, t_start, t_grant, t_free;
static bm_times_t last;

void __attribute__((weak)) bm_bus_taken(void) {
}

void __attribute__((weak)) bm_bus_giving_back(void) {
}

bool __attribute__((weak)) bm_port_emulated(uint8_t port) {
    (void)port;
    return false;
}

static inline uint32_t cycles(void) {
    return m33_hw->dwt_cyccnt;
}

static inline void delay_cycles(uint32_t c) {
    uint32_t t0 = cycles();
    while (cycles() - t0 < c) {
    }
}

static inline uint32_t to_ns(uint32_t c) {
    return (uint32_t)((uint64_t)c * 1000u / cycles_per_us);
}

void bm_init(void) {
    m33_hw->demcr |= M33_DEMCR_TRCENA_BITS;
    m33_hw->dwt_ctrl |= M33_DWT_CTRL_CYCCNTENA_BITS;
    cycles_per_us = clock_get_hz(clk_sys) / 1000000u;
    setup_c = SETUP_NS * cycles_per_us / 1000u;
    strobe_c = STROBE_NS * cycles_per_us / 1000u;
    hold_c = HOLD_NS * cycles_per_us / 1000u;
    timeout_c = GRANT_TIMEOUT_US * cycles_per_us;

    // A0-A7, /IOR, /IOW drive TTL inputs of every card plus 10k pull-ups to 5 V: 8 mA like D0-D7 (rule 5)
    for (uint pin = DPI_PIN_A0; pin <= DPI_PIN_IOW; pin++) {
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_SLOW);
    }
    for (uint pin = DPI_PIN_D0; pin < DPI_PIN_D0 + 8; pin++) {
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
    }
}

const char *__not_in_flash_func(bm_begin)(void) {
    if (!dpi_bus_sapi_running()) {                   // rule 8: in reset /HLDA reads low as well
        return "SAPI off or in reset (/RES low, or /IOR and /IOW both low)";
    }
    if (!gpio_get(DPI_PIN_INTA_HLDA)) {              // rule 1: someone else has the bus
        return "/HLDA is already low: another bus master (or JP2 not in BM)";
    }
    irq_state = save_and_disable_interrupts();
    t_start = cycles();
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_OUT);        // rule 2: /HOLD low (open-drain)
    while (gpio_get(DPI_PIN_INTA_HLDA)) {
        if (cycles() - t_start > timeout_c) {
            gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
            restore_interrupts(irq_state);
            return "no /HLDA within 2 ms (JP1/JP2 not in BM?)";
        }
    }
    t_grant = cycles();
    bm_bus_taken();                                  // devio: core 1 paused, D0-D7 to us
    // rule 3: first the strobes as outputs at H, then the address lines
    gpio_set_mask(STROBE_MASK);
    gpio_set_dir_out_masked(STROBE_MASK);
    gpio_set_dir_out_masked(ADDR_MASK);
    return NULL;
}

void __not_in_flash_func(bm_out)(uint8_t port, uint8_t data) {
    gpio_put_masked(ADDR_MASK | DATA_MASK, ((uint32_t)port << DPI_PIN_A0) | ((uint32_t)data << DPI_PIN_D0));
    gpio_set_dir_out_masked(DATA_MASK);              // data only for writes
    delay_cycles(setup_c);
    gpio_clr_mask(1u << DPI_PIN_IOW);
    delay_cycles(strobe_c);
    gpio_set_mask(1u << DPI_PIN_IOW);                // the card latches on this rising edge
    delay_cycles(hold_c);
    gpio_set_dir_in_masked(DATA_MASK);
}

uint8_t __not_in_flash_func(bm_in)(uint8_t port) {
    gpio_put_masked(ADDR_MASK, (uint32_t)port << DPI_PIN_A0);
    delay_cycles(setup_c);
    gpio_clr_mask(1u << DPI_PIN_IOR);
    delay_cycles(strobe_c);
    uint32_t pins = gpio_get_all();                  // like the Z80: data taken at the end of the strobe
    gpio_set_mask(1u << DPI_PIN_IOR);
    delay_cycles(hold_c);
    return (uint8_t)(pins >> DPI_PIN_D0);
}

uint8_t __not_in_flash_func(bm_in_charged)(uint8_t port, uint8_t charge) {
    gpio_put_masked(ADDR_MASK | DATA_MASK, ((uint32_t)port << DPI_PIN_A0) | ((uint32_t)charge << DPI_PIN_D0));
    gpio_set_dir_out_masked(DATA_MASK);              // no strobe: nobody takes it
    delay_cycles(setup_c);
    gpio_set_dir_in_masked(DATA_MASK);               // let go: only the charge of the lines is left
    return bm_in(port);
}

// The start gate (bm.h): measured 2026-10-26 with bus holdtest, 290 of 290: /HLDA 0.62-0.87 us after WAIT went.
// Another bus master asking (/HOLD low already: a DMA card) or JP1 in INT (/INT0 low): no gate.
#define GATE_TIMEOUT_US 50
const char *__not_in_flash_func(bm_begin_from_wait)(void) {
    if (!dpi_bus_out_of_reset(DPI_GATE_RES_US)) return "SAPI off or in reset";
    if (!gpio_get(DPI_PIN_INTA_HLDA)) return "/HLDA is already low: another bus master (or JP2 not in BM)";
    if (!gpio_get(DPI_PIN_INT_HOLD)) return "/HOLD is low already: another bus master asks (or /INT0, JP1 not in BM)";
    irq_state = save_and_disable_interrupts();
    t_start = cycles();
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_OUT);        // /HOLD low (open-drain)
    delay_cycles(setup_c);
    if (gpio_get(DPI_PIN_INT_HOLD)) {                // it did not go low: WAIT stays, the caller lets the Z80 go
        gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
        restore_interrupts(irq_state);
        return "/HOLD did not go low";
    }
    dpi_bus_wait_release();
    uint32_t t0 = cycles();
    while (gpio_get(DPI_PIN_INTA_HLDA) && cycles() - t0 <= GATE_TIMEOUT_US * cycles_per_us) {
    }
    if (gpio_get(DPI_PIN_INTA_HLDA)) {               // read once more at the limit
        gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
        restore_interrupts(irq_state);
        return "no /HLDA within 50 us after WAIT (JP1/JP2 not in BM?)";
    }
    t_grant = cycles();
    bm_bus_taken();                                  // devio: core 1 paused, D0-D7 to us
    gpio_set_mask(STROBE_MASK);
    gpio_set_dir_out_masked(STROBE_MASK);
    gpio_set_dir_out_masked(ADDR_MASK);
    return NULL;
}

// Experiment for plan 9f (2026-10-26): does the Z80 give the bus from WAIT? RDY forced low over the PIO (GPIO
// override, as the DPI-1 holds it at power-on), wait_us later /HOLD low, then RDY released: the Z80 should end its
// machine cycle and give /HLDA. Returns NULL and the time from the release of RDY to /HLDA; /HOLD let go at once.
const char *__not_in_flash_func(bm_hold_from_wait)(uint32_t wait_us, uint32_t *grant_ns) {
    if (!dpi_bus_sapi_running()) return "SAPI off or in reset";
    if (!gpio_get(DPI_PIN_INTA_HLDA)) return "/HLDA is already low: another bus master (or JP2 not in BM)";
    irq_state = save_and_disable_interrupts();
    gpio_set_outover(DPI_PIN_RDY, GPIO_OVERRIDE_LOW);
    gpio_set_oeover(DPI_PIN_RDY, GPIO_OVERRIDE_HIGH);       // RDY low whatever the PIO does
    delay_cycles(wait_us * cycles_per_us);
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_OUT);               // /HOLD low (open-drain)
    delay_cycles(setup_c);
    bool early = !gpio_get(DPI_PIN_INTA_HLDA);
    gpio_set_oeover(DPI_PIN_RDY, GPIO_OVERRIDE_NORMAL);     // RDY back to the PIO (released)
    gpio_set_outover(DPI_PIN_RDY, GPIO_OVERRIDE_NORMAL);
    uint32_t t0 = cycles();
    const char *err = NULL;
    while (gpio_get(DPI_PIN_INTA_HLDA)) {
        if (cycles() - t0 > timeout_c) {
            err = "no /HLDA within 2 ms after WAIT";
            break;
        }
    }
    *grant_ns = to_ns(cycles() - t0);
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
    t0 = cycles();
    while (!gpio_get(DPI_PIN_INTA_HLDA) && cycles() - t0 < timeout_c) {
    }
    restore_interrupts(irq_state);
    if (!err && early) err = "/HLDA came while WAIT was still held";
    return err;
}

const char *__not_in_flash_func(bm_end)(void) {
    // rule 4: release everything we drove (pull-ups keep /IOR, /IOW high), only then /HOLD
    gpio_set_dir_in_masked(ADDR_MASK | DATA_MASK | STROBE_MASK);
    gpio_put_masked(ADDR_MASK | DATA_MASK | STROBE_MASK, 0);   // output values back to 0 as everywhere else
    bm_bus_giving_back();                            // devio: D0-D7 back, our cycles gone, core 1 runs
    t_free = cycles();
    gpio_set_dir(DPI_PIN_INT_HOLD, GPIO_IN);
    const char *err = NULL;
    while (!gpio_get(DPI_PIN_INTA_HLDA)) {
        if (cycles() - t_free > timeout_c) {
            err = "/HLDA did not go high again within 2 ms";
            break;
        }
    }
    uint32_t t_back = cycles();
    restore_interrupts(irq_state);
    last.grant_ns = to_ns(t_grant - t_start);
    last.held_ns = to_ns(t_free - t_grant);
    last.release_ns = to_ns(t_back - t_free);
    return err;
}

bm_times_t bm_last_times(void) {
    return last;
}
