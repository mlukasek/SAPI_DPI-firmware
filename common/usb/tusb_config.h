// TinyUSB configuration of the DPI (step 16, common/usb.c): console (CDC) + SD card as a USB disk (MSC) + the
// Raspberry Pi reset interface of pico_stdio_usb (picotool, tools/load.py) + from step 19 a second CDC for an
// emulated serial card (DSM-1). Only steps that link dpi_usb see this
// file; the others use the default of pico_stdio_usb (CDC only).

#ifndef DPI_TUSB_CONFIG_H
#define DPI_TUSB_CONFIG_H

#include "pico/stdio_usb.h"

#define CFG_TUSB_RHPORT0_MODE   (OPT_MODE_DEVICE)

#define CFG_TUD_CDC             (2)     // 0 = console (stdio), 1 = DSM-1
#define CFG_TUD_CDC_RX_BUFSIZE  (256)
#define CFG_TUD_CDC_TX_BUFSIZE  (256)
#define CFG_TUD_CDC_EP_BUFSIZE  (64)

#define CFG_TUD_MSC             (1)
#define CFG_TUD_MSC_EP_BUFSIZE  (4096)  // 8 sectors per callback

#define CFG_TUD_VENDOR          (0)     // the reset interface has its own driver (pico_usb_reset)

#endif
