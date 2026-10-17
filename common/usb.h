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
uint32_t usb_disk_write_ago_ms(void);   // since the PC last wrote to the card (repo SDCARD 0 waits 3 s)
uint8_t usb_disk_state(void);           // USB_DISK_DPI or USB_DISK_PC
bool usb_pc(void);                      // a PC has enumerated the DPI
void usb_poll(void);                    // main loop: takes the card back after Eject or when USB is unplugged
void usb_print(void);                   // console: USB and disk state, sectors read and written
void usb_reconnect(void);               // console: a new enumeration (both COM ports go away for a moment)

// Hooks of emulated cards that keep files open on the SD card: before FatFs lets go, after it is back.
void dpi_sd_leaving(void);
void dpi_sd_back(void);

// Second CDC (a COM port of its own on the PC): the serial line of one emulated card (DSM-1, DSP-1). Core 0.
bool usb_serial_claim(const char *who);  // the port for this card; false = another card has it
const char *usb_serial_owner(void);     // the card that has it, or NULL
void usb_serial_describe(const char *what);    // what it is for the console ("DSM-1 line A, 10h")
const char *usb_serial_what(void);      // that, or the owner, or NULL
void usb_serial_start(void);            // start moving bytes (SOF callback every 1 ms)
int usb_serial_read(void);              // a byte from the PC, -1 = none
bool usb_serial_write(uint8_t b);       // a byte to the PC, false = the ring is full
bool usb_serial_connected(void);        // a terminal has the port open (DTR)
