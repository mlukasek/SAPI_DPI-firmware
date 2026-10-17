// VSYS, see vsys.h. Core 0, main loop.

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "hardware/adc.h"
#include "config.h"
#include "vsys.h"

#define LOW_MV 4400u                    // below this the log gets a line (the bus +5 V minus the diode is ~4.7 V)

static uint32_t now_mv, min_mv = UINT32_MAX, max_mv, next_ms, low_logged = UINT32_MAX;
static bool started, told;

static uint32_t measure(void) {
    cyw43_thread_enter();               // no CYW43 SPI transfer while GPIO29 is the ADC input
    adc_gpio_init(PICO_VSYS_PIN);
    adc_select_input(PICO_VSYS_PIN - 26);
    for (int i = 0; i < 2; i++) (void)adc_read();      // the first values come out low
    uint32_t sum = 0;
    for (int i = 0; i < 8; i++) sum += adc_read();
    cyw43_thread_exit();
    return sum * 3u * 3300u / 8u / 4096u;   // VSYS/3, reference 3.3 V
}

void vsys_poll(void) {
    uint32_t ms = to_ms_since_boot(get_absolute_time());
    if ((int32_t)(ms - next_ms) < 0) return;
    if (!started) {
        started = true;
        adc_init();
    }
    next_ms = ms + (ms < 20000u ? 200u : 1000u);
    now_mv = measure();
    if (now_mv < min_mv) min_mv = now_mv;
    if (now_mv > max_mv) max_mv = now_mv;
    if (!told && ms >= 25000u) {                        // once: what the start with Wi-Fi joining looked like
        told = true;
        config_log("power: VSYS %lu.%02lu V, %lu.%02lu-%lu.%02lu V in the first 25 s", (unsigned long)(now_mv / 1000),
                   (unsigned long)(now_mv % 1000 / 10), (unsigned long)(min_mv / 1000), (unsigned long)(min_mv % 1000 / 10),
                   (unsigned long)(max_mv / 1000), (unsigned long)(max_mv % 1000 / 10));
    }
    if (now_mv < LOW_MV && now_mv + 100u < low_logged) {   // low, and 0.1 V lower than the last line
        low_logged = now_mv;
        config_log("power: VSYS only %lu.%02lu V", (unsigned long)(now_mv / 1000), (unsigned long)(now_mv % 1000 / 10));
    }
}

uint32_t vsys_mv(void) {
    return now_mv;
}

uint32_t vsys_min_mv(void) {
    return min_mv == UINT32_MAX ? 0 : min_mv;
}

uint32_t vsys_max_mv(void) {
    return max_mv;
}
