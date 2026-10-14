// DPI firmware, krok 1: blikání LED a printf přes USB
//
// Co si tu vyzkoušet:
//  - stdio_init_all() nastaví stdio podle CMakeLists (u nás USB CDC = virtuální COM port)
//  - LED na Pico 2 W NENÍ na GPIO RP2350, ale na pinu Wi-Fi čipu CYW43 (WL_GPIO0),
//    proto je potřeba cyw43_arch_init() a cyw43_arch_gpio_put()
//  - sleep_ms() a get_absolute_time() z pico_time

#include <stdio.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"

int main(void) {
    stdio_init_all();

    if (cyw43_arch_init() != 0) {
        // bez CYW43 LED neovládneme; aspoň vypisujeme do terminálu
        while (true) {
            printf("cyw43_arch_init selhal\n");
            sleep_ms(1000);
        }
    }

    uint32_t n = 0;
    bool led = false;
    while (true) {
        led = !led;
        cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);

        // čas od startu v ms; po připojení terminálu uvidíte, že běží od resetu
        uint32_t ms = to_ms_since_boot(get_absolute_time());
        printf("DPI hello #%lu, LED %s, t = %lu ms\n",
               (unsigned long)n++, led ? "ON " : "OFF", (unsigned long)ms);

        sleep_ms(500);
    }
}
