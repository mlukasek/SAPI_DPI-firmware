// DPI firmware, step 1: blink the LED, printf over USB, print chip information
//
// What to try here:
//  - stdio_init_all() sets up stdio as configured in CMakeLists (for us USB CDC = virtual COM port)
//  - the LED on the Pico 2 W is NOT on an RP2350 GPIO, it is on a pin of the CYW43 Wi-Fi chip (WL_GPIO0),
//    so cyw43_arch_init() and cyw43_arch_gpio_put() are needed
//  - sleep_ms() and get_absolute_time() come from pico_time
//  - reading a chip register directly through the hardware structs (sysinfo_hw->chip_id)
//    and the same information through an SDK helper (rp2350_chip_version())
//  - stdio_usb_connected(): USB output is lost while no terminal is open, so the chip info
//    is printed again every time a terminal connects

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "pico/unique_id.h"
#include "hardware/clocks.h"
#include "hardware/structs/sysinfo.h"

static void print_chip_info(void) {
    // CHIP_ID register of the SYSINFO block: [31:28] revision, [27:12] part, [11:0] manufacturer
    uint32_t chip_id = sysinfo_hw->chip_id;
    uint32_t revision_field = (chip_id & SYSINFO_CHIP_ID_REVISION_BITS) >> SYSINFO_CHIP_ID_REVISION_LSB;

    // the SDK helper decodes the same field: 2 = A2, 3 = A3/A4
    uint8_t version = rp2350_chip_version();

    // 64-bit unique ID, actually the ID of the QSPI flash chip on the Pico board
    char board_id[2 * PICO_UNIQUE_BOARD_ID_SIZE_BYTES + 1];
    pico_get_unique_board_id_string(board_id, sizeof(board_id));

    printf("\n=== DPI hello ===\n");
    printf("CHIP_ID      : 0x%08lx (revision field %lu)\n", (unsigned long)chip_id, (unsigned long)revision_field);
    printf("chip version : %u%s\n", version,
           version == 2 ? " (A2: erratum E9 applies to GPIO inputs!)" : " (A3 or newer: erratum E9 fixed)");
    printf("board ID     : %s\n", board_id);
    printf("clk_sys      : %lu Hz\n", (unsigned long)clock_get_hz(clk_sys));
    printf("clk_usb      : %lu Hz\n", (unsigned long)clock_get_hz(clk_usb));
    printf("=================\n");
}

int main(void) {
    stdio_init_all();

    if (cyw43_arch_init() != 0) {
        // without CYW43 we cannot drive the LED; at least keep printing to the terminal
        while (true) {
            printf("cyw43_arch_init failed\n");
            sleep_ms(1000);
        }
    }

    uint32_t n = 0;
    bool led = false;
    bool was_connected = false;
    while (true) {
        // a terminal has just been opened -> print the chip info for it
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            print_chip_info();
        }
        was_connected = connected;

        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);

        // time since boot in ms; after connecting the terminal you can see it has been running since reset
        uint32_t ms = to_ms_since_boot(get_absolute_time());
        printf("DPI hello #%lu, LED %s, t = %lu ms\n",
               (unsigned long)n++, led ? "ON " : "OFF", (unsigned long)ms);

        sleep_ms(500);
    }
}
