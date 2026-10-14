// One emulated input port with WAIT: the PIO holds the Z80 with RDY until the ARM supplies the byte
//
// The answer is computed in interrupts, never in the main loop: the main loop can be busy for
// milliseconds (USB printing), and meanwhile the Z80 would stand still in wait states.
//   PIO pushes a request -> "RX FIFO not empty" interrupt -> answer() puts the byte into the TX FIFO
// With a delay the interrupt only starts a hardware alarm, the alarm interrupt answers later.

#include "pico/stdlib.h"
#include "hardware/pio.h"
#include "hardware/irq.h"
#include "dpi_bus.h"
#include "port_wait.h"
#include "port_wait.pio.h"

#define PIO_IRQ_INDEX 1     // each PIO block has two interrupt lines; index 1 stays clear of the CYW43 driver

static PIO pio;
static uint sm, offset;
static volatile bool enabled, configured;
static volatile uint8_t our_port, value;
static volatile bool counting;
static volatile uint32_t delay_us, answered;

static void answer(void) {
    pio_sm_put(pio, sm, value);     // the PIO is waiting in 'pull block', it puts the byte on the bus
    if (counting) {
        value++;
    }
    answered++;
}

static int64_t alarm_callback(alarm_id_t id, void *user_data) {
    (void)id;
    (void)user_data;
    if (enabled) {
        answer();
    }
    return 0;                       // 0 = do not repeat the alarm
}

// "RX FIFO not empty" of our state machine: a Z80 read of our port is waiting
static void pio_irq_handler(void) {
    while (!pio_sm_is_rx_fifo_empty(pio, sm)) {
        (void)pio_sm_get(pio, sm);  // the request itself carries no information
        if (delay_us == 0) {
            answer();
        } else {
            add_alarm_in_us(delay_us, alarm_callback, NULL, true);
        }
    }
}

static void sm_start(void) {
    pio_sm_set_enabled(pio, sm, false);
    pio_sm_clear_fifos(pio, sm);
    port_wait_program_init(pio, sm, offset, our_port);
    configured = true;
    pio_sm_set_enabled(pio, sm, true);
}

// Stop and release RDY and D0-D7 at once, whatever the state machine was doing.
static void sm_stop_and_release(void) {
    pio_sm_set_enabled(pio, sm, false);
    if (configured) {
        pio_sm_exec(pio, sm, pio_encode_set(pio_pindirs, 0));         // RDY released
        pio_sm_exec(pio, sm, pio_encode_mov(pio_pindirs, pio_null));  // D0-D7 released
        pio_sm_clear_fifos(pio, sm);
    }
}

// /RES guard, as in step 4: on reset or power-off stop and release, start again when /RES goes high.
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

void port_wait_init(void) {
    if (!pio_claim_free_sm_and_add_program(&port_wait_program, &pio, &sm, &offset)) {
        panic("no free PIO state machine for port_wait");
    }
    pio_set_input_sync_bypass_with_mask(pio, 0xFFFFFFFFu, (1u << 22) - 1u);   // GP0..GP21 direct
    for (uint pin = 0; pin < 8; pin++) {
        gpio_set_drive_strength(pin, GPIO_DRIVE_STRENGTH_8MA);
        gpio_set_slew_rate(pin, GPIO_SLEW_RATE_SLOW);
    }

    // PIO interrupt: "RX FIFO not empty" of our state machine on interrupt line PIO_IRQ_INDEX.
    // A shared handler, because the same PIO block may also serve the CYW43 Wi-Fi chip.
    uint irq = (uint)pio_get_irq_num(pio, PIO_IRQ_INDEX);
    pio_set_irqn_source_enabled(pio, PIO_IRQ_INDEX, pio_get_rx_fifo_not_empty_interrupt_source(sm), true);
    irq_add_shared_handler(irq, pio_irq_handler, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
    irq_set_enabled(irq, true);

    gpio_set_irq_enabled_with_callback(DPI_PIN_RES, GPIO_IRQ_EDGE_FALL | GPIO_IRQ_EDGE_RISE, true,
                                       res_irq_callback);
}

void port_wait_enable(uint8_t port, uint8_t first_value, bool count_up, uint32_t delay) {
    enabled = false;
    sm_stop_and_release();
    our_port = port;
    value = first_value;
    counting = count_up;
    delay_us = delay > 10000 ? 10000 : delay;
    answered = 0;
    enabled = true;
    if (gpio_get(DPI_PIN_RES)) {
        sm_start();
    }
}

void port_wait_disable(void) {
    enabled = false;
    sm_stop_and_release();
}

uint32_t port_wait_answered(void) {
    return answered;
}
