// DPI firmware, step 1: blink the LED and printf over USB
//
// What to try here:
//  - stdio_init_all() sets up stdio as configured in CMakeLists (for us USB CDC = virtual COM port)
//  - the LED on the Pico 2 W is NOT on an RP2350 GPIO, it is on a pin of the CYW43 Wi-Fi chip (WL_GPIO0),
//    so cyw43_arch_init() and cyw43_arch_gpio_put() are needed
//  - sleep_ms() and get_absolute_time() come from pico_time

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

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
    while (true) {
        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);

        // time since boot in ms; after connecting the terminal you can see it has been running since reset
        uint32_t ms = to_ms_since_boot(get_absolute_time());
        printf("DPI hello #%lu, LED %s, t = %lu ms\n",
               (unsigned long)n++, led ? "ON " : "OFF", (unsigned long)ms);

        sleep_ms(500);
    }
}
