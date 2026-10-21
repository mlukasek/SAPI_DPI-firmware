// The button SW2 of the DPI-1, see button.h.

#include <stdio.h>

#include "pico/stdlib.h"
#include "wifi.h"
#include "usb.h"
#include "commands.h"
#include "notice.h"
#include "button.h"
#if defined(DPI_BOARD_DPI1)
#include "dpi_bus_dpi1.h"
#endif

#define POLL_MS     20u
#define SHORT_MS    60u                 // at least 3 polls down: no glitch counts as a press
#define LONG_MS     2000u
#define NOTICE_MS   10000u

void button_press(bool long_press) {
    static char t[96];
    if (!long_press) {
        if (wifi_state() == WIFI_CONNECTED) {
            snprintf(t, sizeof(t), "DPI %s  http://%s.local/  Wi-Fi %s", wifi_ip(), wifi_host(), wifi_ssid());
        } else {
            snprintf(t, sizeof(t), "DPI: Wi-Fi not connected%s%s", wifi_ssid()[0] ? ", trying " : "", wifi_ssid());
        }
        notice_show(t, NOTICE_MS);
        return;
    }
    bool to_pc = usb_disk_state() != USB_DISK_PC;
    commands_sd_lend(to_pc);
    bool at_pc = usb_disk_state() == USB_DISK_PC;
    // short: the bar on the AND-1V has room for 58 characters
    if (to_pc) notice_show(at_pc ? "DPI: SD card -> PC (USB disk), hold again: back"
                                 : !usb_pc() ? "DPI: SD card stays, no PC on the USB"
                                             : "DPI: SD card stays with SAPI (console)", NOTICE_MS);
    else notice_show(at_pc ? "DPI: SD card stays with the PC, Windows writes"
                           : "DPI: SD card back with SAPI", NOTICE_MS);
}

void button_poll(void) {
#if defined(DPI_BOARD_DPI1)
    static uint32_t next_ms, down_ms;
    static bool down, long_done;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if ((int32_t)(now - next_ms) < 0) return;
    next_ms = now + POLL_MS;
    uint8_t s;
    bool pressed = dpi1_status_recent(&s, 5000u) && !(s & DPI1_S_BTN);
    if (pressed && !down) {
        down = true;
        down_ms = now;
        long_done = false;
    } else if (pressed && !long_done && now - down_ms >= LONG_MS) {
        long_done = true;               // while still held: the SD card goes at once, the release does nothing
        button_press(true);
    } else if (!pressed && down) {
        down = false;
        if (!long_done && now - down_ms >= SHORT_MS) button_press(false);
    }
#endif
}
