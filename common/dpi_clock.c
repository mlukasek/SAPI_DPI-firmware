// System clock of the DPI (dpi_bus.h): the same on both boards

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/vreg.h"
#include "dpi_bus.h"

void dpi_clock_init(uint32_t khz) {
    if (khz > 200000u) {
        vreg_set_voltage(VREG_VOLTAGE_1_15);    // more speed needs a little more core voltage
        sleep_ms(2);
    }
    if (khz != clock_get_hz(clk_sys) / 1000u) {
        set_sys_clock_khz(khz, true);           // also moves clk_peri (SPI) along
    }
}
