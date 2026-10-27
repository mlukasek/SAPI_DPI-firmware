// Bus master of the DPI-1 (bm.h; docs/dpi1.md step 4): the Pico takes the bus from the Z80 and runs its own
// memory and I/O cycles with a full 16-bit address.
//
// The DPI-1 reaches the bus only through its buffers and latches (SAPI_DPI-1/docs/navrh.md, "Bezpečnost"):
//   /HOLD   bit HOLD of the latch U9; /HLDA and /AEN are read from the status register U6
//   A0-A15  latches U7 (CLK_AL) and U8 (CLK_AH), on the bus while MASTER (U9) is 1
//   strobes U4 turns outwards with MASTER: GP12-15 (/MR /MW /IOR /IOW) then drive the bus
//   D0-D7   through U3: DIR_D 0 = Pico -> bus
// Order (navrh.md): HOLD = 1, wait for /HLDA = 0 (2 ms), address into U7/U8, GP12-15 outputs at 1, MASTER = 1,
// cycles; MASTER = 0, GP12-15 inputs, HOLD = 0. /HOLD is asked for while the port framework still runs: the Z80
// finishes its cycles (the emulated cards answer them). Only once /HLDA is low does the ARM take every pin
// (dpi1_bus_lend), interrupts off until bm_end.
//
// Cycle timing as bm.c on the DPI-1L (a Z80 at 4 MHz): address and data -> 100 ns -> strobe low 600 ns ->
// (a read takes D0-D7 now) -> strobe high -> 60 ns. A new address costs ~300 ns more (PB -> U7, U8).

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/sync.h"
#include "hardware/structs/m33.h"
#include "hardware/structs/sio.h"
#include "dpi_bus.h"
#include "sniffer.h"
#include "bm.h"
#include "memwin.h"

#define SETUP_NS   100
#define STROBE_NS  600
#define SLOW_NS   1500                  // bm_mem_slow: AND-1V answers in its window, at the latest after ~650 ns
#define HOLD_NS     60
#define LATCH_NS   100                  // PB settles before a latch clock, the clock pulse itself
#define GRANT_TIMEOUT_US 2000
#define HLDA_WAIT_US     30             // mem1 runs: /HOLD -> /HLDA, measured 8-12 us

#define PB_MASK     (0xFFu << DPI_PIN_PB0)
#define STROBES     ((1u << DPI_PIN_MR) | (1u << DPI_PIN_MW) | (1u << DPI_PIN_IOR) | (1u << DPI_PIN_IOW))

static uint32_t cycles_per_us, setup_c, strobe_c, hold_c, latch_c, slow_c, mem_c;
static uint32_t irq_state, t_start, t_grant, t_free;
static uint8_t latch_base;              // U9 before the session (LED, ...)
static int addr_lo = -1, addr_hi = -1;  // what U7 and U8 hold (-1: unknown)
static bm_times_t last;

bool __attribute__((weak)) bm_port_emulated(uint8_t port) {
    (void)port;
    return false;
}

static inline uint32_t cycles(void) {
    return m33_hw->dwt_cyccnt;
}

static inline void __not_in_flash_func(delay_cycles)(uint32_t c) {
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
    latch_c = LATCH_NS * cycles_per_us / 1000u;
    slow_c = SLOW_NS * cycles_per_us / 1000u;
    if (!mem_c) mem_c = strobe_c;
}

void bm_mem_slow(bool on) {
    mem_c = on ? slow_c : strobe_c;
}

// one byte from PB into a latch (U7 or U8): PB driven, a rising edge on the clock
static void __not_in_flash_func(latch_put)(uint pin, uint8_t v) {
    gpio_put_masked(PB_MASK, (uint32_t)v << DPI_PIN_PB0);
    gpio_set_dir_out_masked(PB_MASK);
    delay_cycles(latch_c);
    gpio_put(pin, 1);
    delay_cycles(latch_c);
    gpio_put(pin, 0);
}

static void __not_in_flash_func(address)(uint16_t a) {
    if ((int)(a & 0xFFu) != addr_lo) {
        addr_lo = a & 0xFFu;
        latch_put(DPI_PIN_CLK_AL, (uint8_t)addr_lo);
    }
    if ((int)(a >> 8) != addr_hi) {
        addr_hi = a >> 8;
        latch_put(DPI_PIN_CLK_AH, (uint8_t)addr_hi);
    }
}

static void __not_in_flash_func(write_cycle)(uint strobe, uint32_t strobe_c, uint16_t a, uint8_t d) {
    address(a);
    gpio_put_masked(PB_MASK, (uint32_t)d << DPI_PIN_PB0);
    gpio_set_dir_out_masked(PB_MASK);
    gpio_put(DPI_PIN_DIR_D, 0);                     // U3: Pico -> bus (still closed)
    gpio_put(DPI_PIN_OE_D, 0);                      // the byte onto D0-D7
    delay_cycles(setup_c);
    gpio_put(strobe, 0);
    delay_cycles(strobe_c);
    gpio_put(strobe, 1);                            // the card latches on this rising edge
    delay_cycles(hold_c);
    gpio_put(DPI_PIN_OE_D, 1);
    gpio_put(DPI_PIN_DIR_D, 1);
    gpio_set_dir_in_masked(PB_MASK);
}

static uint8_t __not_in_flash_func(read_cycle)(uint strobe, uint32_t strobe_c, uint16_t a) {
    address(a);
    gpio_set_dir_in_masked(PB_MASK);
    gpio_put(DPI_PIN_OE_D, 0);                      // U3: bus -> Pico (DIR_D is 1)
    delay_cycles(setup_c);
    gpio_put(strobe, 0);
    delay_cycles(strobe_c);
    uint32_t pins = sio_hw->gpio_in;                // like the Z80: data taken at the end of the strobe
    gpio_put(strobe, 1);
    delay_cycles(hold_c);
    gpio_put(DPI_PIN_OE_D, 1);
    return (uint8_t)(pins >> DPI_PIN_PB0);
}

void __not_in_flash_func(bm_out)(uint8_t port, uint8_t data) {
    write_cycle(DPI_PIN_IOW, strobe_c, port, data); // A8-A15 = 0
}

uint8_t __not_in_flash_func(bm_in)(uint8_t port) {
    return read_cycle(DPI_PIN_IOR, strobe_c, port);
}

// D0-D7 charged to v through U3 at address a, without a strobe (nobody takes it), then let go (bm_in_charged)
static void __not_in_flash_func(charge)(uint16_t a, uint8_t v) {
    address(a);
    gpio_put_masked(PB_MASK, (uint32_t)v << DPI_PIN_PB0);
    gpio_set_dir_out_masked(PB_MASK);
    gpio_put(DPI_PIN_DIR_D, 0);                     // U3: Pico -> bus
    gpio_put(DPI_PIN_OE_D, 0);                      // the charge onto D0-D7
    delay_cycles(setup_c);
    gpio_put(DPI_PIN_OE_D, 1);                      // let go: only the charge of the lines is left
    gpio_put(DPI_PIN_DIR_D, 1);
    gpio_set_dir_in_masked(PB_MASK);
}

uint8_t __not_in_flash_func(bm_in_charged)(uint8_t port, uint8_t v) {
    charge(port, v);
    return read_cycle(DPI_PIN_IOR, strobe_c, port);
}

uint8_t __not_in_flash_func(bm_mem_read_charged)(uint16_t addr, uint8_t v) {
    charge(addr, v);
    return read_cycle(DPI_PIN_MR, mem_c, addr);
}

// RAM-1V emulated by the DPI (memwin.h): its addresses are in the Pico, nobody answers there on the bus
void __not_in_flash_func(bm_mem_write)(uint16_t addr, uint8_t data) {
    if (memwin_owns(addr)) {
        memwin_image()[addr] = data;
        return;
    }
    write_cycle(DPI_PIN_MW, mem_c, addr, data);
}

uint8_t __not_in_flash_func(bm_mem_read)(uint16_t addr) {
    if (memwin_owns(addr)) return memwin_image()[addr];
    return read_cycle(DPI_PIN_MR, mem_c, addr);
}

static const char *take_bus(void);

static const char *begin(bool soon);

const char *bm_begin(void) {
    return begin(false);
}

// bm_begin 10 ms after a reset already (bm.h): the ECMON signature when the start gate failed after the WAIT went
const char *bm_begin_soon(void) {
    return begin(true);
}

static const char *begin(bool soon) {
    if (soon ? !dpi_bus_out_of_reset(DPI_GATE_RES_US) : !dpi_bus_sapi_running()) {    // in reset /HLDA reads low
        return "SAPI off or in reset";
    }
    if (!(dpi1_status() & DPI1_S_HLDA)) {           // someone else has the bus
        return "/HLDA is already low: another bus master";
    }
    latch_base = dpi1_latch();
    t_start = cycles();
    // /HOLD low; the port framework still answers the Z80. PB busy = the Z80 waits for core 1: "no /HLDA" at once,
    // bm_begin_retry serves it and tries again (2026-10-27: before, 2 x 100 ms of trying with core 0 standing)
    if (!dpi1_latch_write_try(latch_base | DPI1_L_HOLD)) return "no /HLDA: the Z80 waits for core 1";
    uint32_t t0 = time_us_32();
    if (dpi1_win_active()) {
        // mem1 (memory window, RAM-1V): U6 is read once a ms only; /HLDA comes within 8-12 us. The check of /HLDA
        // below (U6 by the SIO, the bus lent) decides.
        busy_wait_us(HLDA_WAIT_US);
    } else {
        while (dpi1_status() & DPI1_S_HLDA) {
            if (time_us_32() - t0 > GRANT_TIMEOUT_US) {
                dpi1_latch_write(latch_base);
                return "no /HLDA within 2 ms";
            }
        }
    }
    return take_bus();
}

// bm_begin after /HLDA: the bus lent by the state machine, then ours
static const char *take_bus(void) {
    t_grant = cycles();
    irq_state = save_and_disable_interrupts();
    if (!dpi1_bus_lend()) {
        restore_interrupts(irq_state);
        dpi1_latch_write(latch_base);
        return "the bus is busy (the 'all' mode of the sniffer?)";
    }
    uint8_t st = dpi1_status_raw();
    if ((st & DPI1_S_HLDA) || !(st & DPI1_S_AEN)) {  // the Z80 must be off the bus, the 8282 of ARB-1C too (JP3)
        dpi1_bus_return();
        restore_interrupts(irq_state);
        dpi1_latch_write(latch_base);
        return (st & DPI1_S_HLDA) ? "/HLDA went high again" : "/AEN low with /HLDA low: JP3 on ARB-1C not in AEN?";
    }
    // the strobes first as outputs at 1 (U4 turns outwards with MASTER), then the address, then MASTER
    gpio_put_masked(STROBES, STROBES);
    gpio_set_dir_out_masked(STROBES);
    addr_lo = addr_hi = -1;
    address(0);
    gpio_set_dir_in_masked(PB_MASK);
    dpi1_latch_raw(latch_base | DPI1_L_HOLD | DPI1_L_MASTER);
    return NULL;
}

// The start gate (bm.h, plan 9f; DPI-1 since 2026-10-26): WAIT held by the DPI, /HOLD into U9, WAIT released, /HLDA
// from U6 within 50 us. Not with mem1 (the memory window, RAM-1V): the latch write would cut the cycle the Z80
// waits in (review 2026-10-26). U6 has no /HOLD: another bus master asking at the same time is not seen (rev 1.1);
// at a power-on no DMA runs yet.
#define GATE_TIMEOUT_US 50
const char *bm_begin_from_wait(void) {
    if (!dpi_bus_out_of_reset(DPI_GATE_RES_US)) return "SAPI off or in reset";
    if (dpi1_win_active()) return "the memory window or RAM-1V runs (mem1): no gate";
    if (!(dpi1_status() & DPI1_S_HLDA)) return "/HLDA is already low: another bus master";
    latch_base = dpi1_latch();
    t_start = cycles();
    dpi1_latch_write(latch_base | DPI1_L_HOLD);     // /HOLD low first, then the WAIT goes
    uint32_t s = save_and_disable_interrupts();     // no interrupt in the 50 us (review 2026-10-26)
    dpi_bus_wait_release();
    uint32_t t0 = time_us_32();
    while ((dpi1_status() & DPI1_S_HLDA) && time_us_32() - t0 <= GATE_TIMEOUT_US) {
    }
    bool given = !(dpi1_status() & DPI1_S_HLDA);    // read once more at the limit
    restore_interrupts(s);
    if (!given) {
        dpi1_latch_write(latch_base);
        return "no /HLDA within 50 us after WAIT";
    }
    return take_bus();
}

// Experiment for plan 9f (bm.h): RDY low by the pad override (1 = RDY low through the 74LS05), wait_us, /HOLD into
// U9, RDY released: the time to /HLDA in U6 (read by polling: about 1 us steps); /HOLD let go at once.
const char *bm_hold_from_wait(uint32_t wait_us, uint32_t *grant_ns) {
    if (!dpi_bus_sapi_running()) return "SAPI off or in reset";
    if (dpi1_win_active()) return "the memory window or RAM-1V runs (mem1)";
    if (!(dpi1_status() & DPI1_S_HLDA)) return "/HLDA is already low: another bus master";
    uint8_t base = dpi1_latch();
    gpio_set_outover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);
    gpio_set_oeover(DPI_PIN_WAIT, GPIO_OVERRIDE_HIGH);
    busy_wait_us(wait_us);
    dpi1_latch_write(base | DPI1_L_HOLD);
    bool early = !(dpi1_status() & DPI1_S_HLDA);
    gpio_set_oeover(DPI_PIN_WAIT, GPIO_OVERRIDE_NORMAL);
    gpio_set_outover(DPI_PIN_WAIT, GPIO_OVERRIDE_NORMAL);
    uint32_t c0 = cycles(), t0 = time_us_32();
    const char *err = NULL;
    while (dpi1_status() & DPI1_S_HLDA) {
        if (time_us_32() - t0 > 2000u) {
            err = "no /HLDA within 2 ms after WAIT";
            break;
        }
    }
    *grant_ns = to_ns(cycles() - c0);
    dpi1_latch_write(base);
    t0 = time_us_32();
    while (!(dpi1_status() & DPI1_S_HLDA) && time_us_32() - t0 < 2000u) {
    }
    if (!err && early) err = "/HLDA came while WAIT was still held";
    return err;
}

const char *bm_end(void) {
    dpi1_latch_raw(latch_base | DPI1_L_HOLD);       // MASTER off: U7, U8 off the bus, U4 back to bus -> Pico
    gpio_set_dir_in_masked(STROBES);
    dpi1_bus_return();
    t_free = cycles();
    restore_interrupts(irq_state);
    dpi1_latch_write(latch_base);                   // /HOLD high: the Z80 goes on
    const char *err = NULL;
    uint32_t t0 = time_us_32();
    if (dpi1_win_active()) {
        busy_wait_us(HLDA_WAIT_US);     // as in bm_begin
    } else {
        while (!(dpi1_status() & DPI1_S_HLDA)) {
            if (time_us_32() - t0 > GRANT_TIMEOUT_US) {
                err = "/HLDA did not go high again within 2 ms";
                break;
            }
        }
    }
    uint32_t t_back = cycles();
    last.grant_ns = to_ns(t_grant - t_start);
    last.held_ns = to_ns(t_free - t_grant);
    last.release_ns = to_ns(t_back - t_free);
    return err;
}

bm_times_t bm_last_times(void) {
    return last;
}
