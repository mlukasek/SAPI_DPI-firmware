// One emulated input port: the PIO answers Z80 reads (IN) of a chosen port with bytes from the ARM

#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "dpi_bus.h"
#include "port_in.h"
#include "port_in.pio.h"

static PIO pio;
static uint sm, offset;
static volatile bool enabled;       // the user wants the port on
static volatile bool configured;    // the state machine has our pin mapping (OUT pins = D0-D7)
static volatile uint8_t our_port;

// (Re)start the state machine from the beginning of the program with Y = our_port.
static void sm_start(void) {
    pio_sm_set_enabled(pio, sm, false);
    pio_sm_clear_fifos(pio, sm);
    port_in_program_init(pio, sm, offset, our_port);
    configured = true;
    pio_sm_set_enabled(pio, sm, true);
}

// Stop the state machine and release D0-D7 at once, whatever instruction it was in.
static void sm_stop_and_release(void) {
    pio_sm_set_enabled(pio, sm, false);
    // An instruction executed directly by the ARM: 'mov pindirs, null' = all OUT pins (D0-D7) to input.
    // Only with our pin mapping: before the first start the OUT pins of this state machine are undefined
    // and the same PIO block may serve the CYW43 Wi-Fi chip.
    if (configured) {
        pio_sm_exec(pio, sm, pio_encode_mov(pio_pindirs, pio_null));
    }
}

// /RES guard. A falling /RES means reset or power-off; at power-off /IOR also reads low and the
// state machine could stay in 'wait 1 jmppin' with D0-D7 driven into an unpowered SAPI.
// So on /RES low: stop and release; on /RES high again: start over (if the port is on).
static void res_irq_callback(uint gpio, uint32_t events) {
    if (gpio != DPI_PIN_RES) {
        return;
    }
    if (events & GPIO_IRQ_EDGE_FALL) {
        sm_stop_and_release();
    }
    if ((events & GPIO_IRQ_EDGE_RISE) && enabled && gpio_get(DPI_PIN_RES)) {
        sm_start();
    }
}

void port_in_init(void) {
    if (!pio_claim_free_sm_and_add_program(&port_in_program, &pio, &sm, &offset)) {
        panic("no free PIO state machine for port_in");
    }
    // direct inputs, no 2-cycle synchroniser (navrh.md rule 3): GP0..GP21
    pio_set_input_sync_bypass_with_mask(pio, 0xFFFFFFFFu, (1u << 22) - 1u);

    // D0-D7 drive strength 8 mA, slow slew (navrh.md rule 5); everything else stays as dpi_bus_init_passive() left it
    for (uint pin = 0; pin < 8; pin++) {
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_SLOW);
    }

    gpio_set_irq_enabled_with_callback(DPI_PIN_RES, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true,
                                       res_irq_callback);
}

void port_in_enable(uint8_t port) {
    our_port = port;
    enabled = true;
    if (gpio_get(DPI_PIN_RES)) {
        sm_start();
    }
}

void port_in_disable(void) {
    enabled = false;
    sm_stop_and_release();
}

bool port_in_enabled(void) {
    return enabled;
}

bool port_in_put(uint8_t value) {
    if (pio_sm_is_tx_fifo_full(pio, sm)) {
        return false;
    }
    pio_sm_put(pio, sm, value);
    return true;
}
