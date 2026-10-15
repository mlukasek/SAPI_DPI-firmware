// USB of the DPI (step 16): console (CDC) + the SD card lent to the PC as a USB disk (MSC) + reset interface.
//
// The SD card has one owner at a time. Lent: FatFs is unmounted, the PC reads and writes sectors, the Repository
// API gets errors for file commands. Back (Eject in Windows, USB unplugged, 'sdcard sapi', SDCARD B0h 00): FatFs is
// mounted again, the current directory restored.
// Core 0. The sector callbacks run in the low-priority USB interrupt of pico_stdio_usb (also core 0).

#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { USB_DISK_DPI = 0, USB_DISK_PC = 1 };
enum { USB_LEND_OK = 0, USB_LEND_NO_USB, USB_LEND_NO_CARD };

int usb_disk_lend(void);                // give the card to the PC (repository files must be closed first)
void usb_disk_return(void);             // take it back (FatFs mounted again)
uint8_t usb_disk_state(void);           // USB_DISK_DPI or USB_DISK_PC
void usb_poll(void);                    // main loop: takes the card back after Eject or when USB is unplugged
void usb_print(void);                   // console: USB and disk state, sectors read and written

// Hooks of emulated cards that keep files open on the SD card: before FatFs lets go, after it is back.
void dpi_sd_leaving(void);
void dpi_sd_back(void);
