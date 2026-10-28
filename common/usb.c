// USB of the DPI, see usb.h (step 16). Descriptors in place of the default ones of pico_stdio_usb
// (PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0): the same CDC console and reset interface, plus a mass storage
// interface (MSC) for the SD card.

#include <stdio.h>
#include <string.h>

#include "pico/stdlib.h"
#include "cards.h"
#include "pico/unique_id.h"
#include "pico/usb_reset.h"
#include "pico/bootrom.h"
#include "tusb.h"
#include "ff.h"
#include "hw_config.h"
#include "sd_card.h"
#include "usb.h"
#include "board.h"
#include "config.h"
#include "shell.h"
#include "sdhealth.h"

// ---- descriptors ----

#define ITF_CDC     0           // two interfaces (control + data)
#define ITF_RESET   2           // = PICO_USB_RESET_MS_OS_20_DESCRIPTOR_ITF (default 2): Windows needs no driver
#define ITF_MSC     3
#define ITF_CDC2    4           // two interfaces: the serial line of an emulated card (DSM-1)
#define ITF_COUNT   6

#define EP_CDC_CMD  0x81
#define EP_CDC_OUT  0x02
#define EP_CDC_IN   0x82
#define EP_MSC_OUT  0x03
#define EP_MSC_IN   0x83
#define EP_CDC2_CMD 0x84
#define EP_CDC2_OUT 0x05
#define EP_CDC2_IN  0x85

enum { STR_LANG, STR_MANUF, STR_PRODUCT, STR_SERIAL, STR_CDC, STR_RESET, STR_MSC, STR_CDC2, STR_COUNT };

static const tusb_desc_device_t desc_device = {
    .bLength = sizeof(tusb_desc_device_t),
    .bDescriptorType = TUSB_DESC_DEVICE,
    .bcdUSB = 0x0210,           // 2.1: Windows reads the MS OS 2.0 descriptor of the reset interface (usb_reset.c)
    .bDeviceClass = TUSB_CLASS_MISC,
    .bDeviceSubClass = MISC_SUBCLASS_COMMON,
    .bDeviceProtocol = MISC_PROTOCOL_IAD,
    .bMaxPacketSize0 = CFG_TUD_ENDPOINT0_SIZE,
    .idVendor = 0x2E8A,         // Raspberry Pi
    .idProduct = 0x0009,        // Pico SDK CDC: the same as before, so Windows keeps the COM port number
    .bcdDevice = 0x0100,
    .iManufacturer = STR_MANUF,
    .iProduct = STR_PRODUCT,
    .iSerialNumber = STR_SERIAL,
    .bNumConfigurations = 1,
};

#define DESC_LEN (TUD_CONFIG_DESC_LEN + TUD_CDC_DESC_LEN + TUD_RPI_RESET_DESC_LEN + TUD_MSC_DESC_LEN + TUD_CDC_DESC_LEN)

static const uint8_t desc_config[DESC_LEN] = {
    TUD_CONFIG_DESCRIPTOR(1, ITF_COUNT, 0, DESC_LEN, 0, 250),
    TUD_CDC_DESCRIPTOR(ITF_CDC, STR_CDC, EP_CDC_CMD, 8, EP_CDC_OUT, EP_CDC_IN, 64),
    TUD_RPI_RESET_DESCRIPTOR(ITF_RESET, STR_RESET),
    TUD_MSC_DESCRIPTOR(ITF_MSC, STR_MSC, EP_MSC_OUT, EP_MSC_IN, 64),
    TUD_CDC_DESCRIPTOR(ITF_CDC2, STR_CDC2, EP_CDC2_CMD, 8, EP_CDC2_OUT, EP_CDC2_IN, 64),
};

static char serial[PICO_UNIQUE_BOARD_ID_SIZE_BYTES * 2 + 1];

static const char *const strings[STR_COUNT] = {
    [STR_MANUF] = "Raspberry Pi",
    [STR_PRODUCT] = DPI_BOARD_NAME,
    [STR_SERIAL] = serial,
    [STR_CDC] = "DPI console",
    [STR_RESET] = "Reset",
    [STR_MSC] = "DPI SD card",
    [STR_CDC2] = "DPI serial (DSM-1)",
};

const uint8_t *tud_descriptor_device_cb(void) {
    return (const uint8_t *)&desc_device;
}

const uint8_t *tud_descriptor_configuration_cb(uint8_t index) {
    (void)index;
    return desc_config;
}

const uint16_t *tud_descriptor_string_cb(uint8_t index, uint16_t langid) {
    (void)langid;
    static uint16_t out[32];
    uint8_t n;
    if (!serial[0]) {
        pico_get_unique_board_id_string(serial, sizeof(serial));   // the same serial number as before
    }
    if (index == STR_LANG) {
        out[1] = 0x0409;        // English
        n = 1;
    } else {
        if (index >= STR_COUNT) return NULL;
        const char *s = strings[index];
        for (n = 0; n < 31 && s[n]; n++) out[1 + n] = (uint8_t)s[n];
    }
    out[0] = (uint16_t)((TUSB_DESC_STRING << 8) | (2 * n + 2));
    return out;
}

// ---- the disk ----

static volatile bool lent;              // the PC has the card; read only by the USB interrupt
static volatile bool attention;         // tell the PC once that the medium changed
static volatile bool eject_request;     // Windows ejected the disk: the main loop takes the card back
static uint32_t sectors;
static volatile uint32_t sectors_read, sectors_written, errors;
static volatile uint32_t tur_count, last_cmd_ms;   // how often the PC asks "medium ready?", when it last did anything

static void seen(void) {
    last_cmd_ms = to_ms_since_boot(get_absolute_time());
}
static char cwd[128];                   // repository directory, restored when the card comes back

// emulated cards with files on the SD card (common/dpp1.c); without them nothing to do
void __attribute__((weak)) dpi_sd_leaving(void) {
}

void __attribute__((weak)) dpi_sd_back(void) {
}

static sd_card_t *card(void) {
    return sd_get_by_num(0);
}

int usb_disk_lend(void) {
    if (lent) return USB_LEND_OK;
    if (!tud_mounted()) return USB_LEND_NO_USB;     // no PC (the DPI may run from the SAPI power alone)
    sd_card_t *sd = card();
    if (!sd || (sd->state.m_Status & (STA_NOINIT | STA_NODISK))) return USB_LEND_NO_CARD;
    if (f_getcwd(cwd, sizeof(cwd)) != FR_OK) strcpy(cwd, "/");
    sectors = sd->get_num_sectors(sd);
    config_log("SD card lent to the PC as a USB disk (%lu MB)", (unsigned long)(sectors / 2048));  // still mounted
    dpi_sd_leaving();                   // emulated cards close their files (PMD32-SD images)
    f_mount(NULL, "0:", 0);             // FatFs lets go: from now on every f_* answers FR_NOT_ENABLED
    sectors_read = sectors_written = errors = tur_count = 0;
    seen();                             // the PC gets PC_IDLE_MS to start asking
    attention = true;
    lent = true;                        // the USB interrupt may use the card from here on
    return USB_LEND_OK;
}

// The PC wrote a moment ago: Windows may not be done (a copy, the FAT and the directory after it). Taking the
// card then could leave a file half written; 'Take the card back' answers busy instead (2026-10-17).
#define PC_WRITE_QUIET_MS 3000
static volatile uint32_t last_write_ms;

uint32_t usb_disk_write_ago_ms(void) {
    uint32_t last = last_write_ms;      // first: the USB interrupt may store a newer time meanwhile (plan 12.3)
    int32_t ago = (int32_t)(to_ms_since_boot(get_absolute_time()) - last);
    return ago < 0 ? 0 : (uint32_t)ago;
}

static void disk_return(const char *why) {
    if (!lent) return;
    lent = false;                       // the PC sees "medium not present" from the next command
    // Runs on core 0 like the USB interrupt, so no sector callback is half done here.
    sd_card_t *sd = card();
    FRESULT fr = f_mount(&sd->state.fatfs, "0:", 1);
    if (fr == FR_OK && f_chdir(cwd) != FR_OK) f_chdir("0:/");
    if (fr == FR_OK) dpi_sd_back();
    config_log("SD card back from the PC (%s, FatFs %d): %lu sectors read, %lu written, %lu errors", why, fr,
               (unsigned long)sectors_read, (unsigned long)sectors_written, (unsigned long)errors);
}

void usb_disk_return(void) {
    disk_return("SDCARD SAPI");
}

bool repo_sdcard_lent(void) {
    return lent;
}

uint8_t usb_disk_state(void) {
    return lent ? USB_DISK_PC : USB_DISK_DPI;
}

// Windows asks TEST UNIT READY about once a second while it holds the disk, even when idle (measured
// 2026-10-15). Eject in Windows stops the whole USB device without telling the disk: the questions just end.
#define PC_IDLE_MS 5000

static volatile bool serial_on;

// second CDC diagnostics (2026-10-16: COM18 stopped after hours without a replug; usb_print shows these)
static volatile uint32_t sof_count, suspends, resumes, rx_bytes, tx_bytes;
static volatile bool resumed;
static uint32_t sof_restarts;

void tud_suspend_cb(bool remote_wakeup_en) {
    (void)remote_wakeup_en;
    suspends++;
}

void tud_resume_cb(void) {
    resumes++;
    resumed = true;
}

#define SOF_SILENT_MS 100

void usb_poll(void) {
    // A bus reset (USB plugged in after the start, Eject in Windows, a new enumeration) clears the whole state of
    // TinyUSB (usbd.c configuration_reset), the SOF callback that moves the second CDC included: switch it on again
    // whenever the device is mounted anew. (2026-10-15: the Pico started from the bus, USB came later, COM18 dead.)
    // Also after a resume, and whenever the SOFs stop although the device is mounted and not suspended: the host
    // sends one every millisecond, so a silence means the callback is off, whatever switched it off.
    static bool was_mounted;
    static uint32_t last_sof, last_change_ms;
    bool mounted = tud_mounted();
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (mounted && !was_mounted && serial_on) tud_sof_cb_enable(true);
    was_mounted = mounted;
    if (resumed) {
        resumed = false;
        if (serial_on) tud_sof_cb_enable(true);
    }
    if (sof_count != last_sof) {
        last_sof = sof_count;
        last_change_ms = now;
    } else if (serial_on && mounted && !tud_suspended() && now - last_change_ms > SOF_SILENT_MS) {
        tud_sof_cb_enable(true);
        sof_restarts++;
        last_change_ms = now;
    }
    if (!lent) return;
    // last_cmd_ms first: the USB interrupt may set a newer time meanwhile, and "now - newer" would wrap to a huge
    // number (that returned the card in the middle of a copy, 2026-10-15)
    uint32_t last = last_cmd_ms;
    bool idle = (int32_t)(to_ms_since_boot(get_absolute_time()) - last) > PC_IDLE_MS;
    if (eject_request || !tud_mounted() || idle) {
        disk_return(eject_request ? "ejected" : !tud_mounted() ? "USB gone" : "the PC stopped asking (Eject in Windows)");
        eject_request = false;
    }
}

void usb_print(void) {
    sh_head("USB", "%s", tud_mounted() ? "connected to a PC" : "no PC");
    sh_line("1st COM", "this console");
    sh_line("2nd COM", "%s%s", usb_serial_what() ? usb_serial_what() : "not used",
            usb_serial_what() ? (tud_cdc_n_connected(1) ? ", open on the PC" : ", not open on the PC") : "");
    sh_line("SD card", "%s", lent ? "on the PC as a USB disk ('sd sapi' takes it back)" : "with SAPI ('sd pc' lends it)");
    if (lent) {
        sh_line("USB disk", "%lu MB, %lu sectors read, %lu written, %lu errors", (unsigned long)(sectors / 2048),
                (unsigned long)sectors_read, (unsigned long)sectors_written, (unsigned long)errors);
    }
    if (sh_detail()) {
        if (lent) {
            sh_line("SCSI", "TEST UNIT READY %lu, the last command %ld ms ago", (unsigned long)tur_count,
                    (long)(int32_t)(to_ms_since_boot(get_absolute_time()) - last_cmd_ms));
        }
        sh_line("2nd COM", "DTR %u, %s, SOF %lu (restarted %lu), suspends %lu, resumes %lu",
                tud_cdc_n_connected(1) ? 1 : 0, tud_suspended() ? "suspended" : "awake", (unsigned long)sof_count,
                (unsigned long)sof_restarts, (unsigned long)suspends, (unsigned long)resumes);
        sh_line("bytes", "%lu from the PC, %lu to the PC", (unsigned long)rx_bytes, (unsigned long)tx_bytes);
    }
}

// A new enumeration without a reset of the Pico: both COM ports go away for a moment (the console too) and come back.
void usb_reconnect(void) {
    tud_disconnect();
    dpi_serve_ms(300);
    tud_connect();
}

// ---- MSC callbacks (TinyUSB, low-priority USB interrupt on core 0) ----
//
// Eject in Windows removes the whole USB device, the console too, until the cable is plugged in again (with one
// LUN and also with two as a card reader, measured 2026-10-15). The card comes back to the DPI then (usb_poll).

void tud_msc_inquiry_cb(uint8_t lun, uint8_t vendor_id[8], uint8_t product_id[16], uint8_t product_rev[4]) {
    (void)lun;
    memcpy(vendor_id, DPI_BOARD_NAME "        ", 8);   // padded with spaces to 8
    memcpy(product_id, "SD card         ", 16);
    memcpy(product_rev, "1.0 ", 4);
}

bool tud_msc_test_unit_ready_cb(uint8_t lun) {
    seen();
    tur_count++;
    if (!lent) {
        tud_msc_set_sense(lun, SCSI_SENSE_NOT_READY, 0x3A, 0x00);         // medium not present
        return false;
    }
    if (attention) {
        attention = false;
        tud_msc_set_sense(lun, SCSI_SENSE_UNIT_ATTENTION, 0x28, 0x00);    // medium may have changed
        return false;
    }
    return true;
}

void tud_msc_capacity_cb(uint8_t lun, uint32_t *block_count, uint16_t *block_size) {
    (void)lun;
    *block_count = lent ? sectors : 0;
    *block_size = 512;
}

bool tud_msc_start_stop_cb(uint8_t lun, uint8_t power_condition, bool start, bool load_eject) {
    (void)lun;
    (void)power_condition;
    if (load_eject && !start && lent) {
        eject_request = true;           // Eject in Windows: the card goes back to the DPI
    }
    return true;
}

bool tud_msc_is_writable_cb(uint8_t lun) {
    (void)lun;
    return true;
}

int32_t tud_msc_read10_cb(uint8_t lun, uint32_t lba, uint32_t offset, void *buffer, uint32_t bufsize) {
    (void)lun;
    (void)offset;                       // always 0: the buffer is a multiple of 512
    seen();
    if (!lent) return -1;
    sd_card_t *sd = card();
    uint32_t n = bufsize / 512;
    if (sd->read_blocks(sd, buffer, lba, n) != SD_BLOCK_DEVICE_ERROR_NONE) {
        errors++;
        return -1;
    }
    sectors_read += n;
    return (int32_t)(n * 512);
}

int32_t tud_msc_write10_cb(uint8_t lun, uint32_t lba, uint32_t offset, uint8_t *buffer, uint32_t bufsize) {
    (void)lun;
    (void)offset;
    seen();
    if (!lent) return -1;
    sd_card_t *sd = card();
    uint32_t n = bufsize / 512;
    if (sd->write_blocks(sd, buffer, lba, n) != SD_BLOCK_DEVICE_ERROR_NONE) {
        errors++;
        return -1;
    }
    sectors_written += n;
    sd_health_written(n);
    last_write_ms = to_ms_since_boot(get_absolute_time());
    return (int32_t)(n * 512);
}

int32_t tud_msc_scsi_cb(uint8_t lun, uint8_t const scsi_cmd[16], void *buffer, uint16_t bufsize) {
    (void)buffer;
    (void)bufsize;
    if (scsi_cmd[0] == SCSI_CMD_PREVENT_ALLOW_MEDIUM_REMOVAL) {
        return 0;                       // allowed, nothing to do
    }
    tud_msc_set_sense(lun, SCSI_SENSE_ILLEGAL_REQUEST, 0x20, 0x00);       // invalid command
    return -1;
}

// ---- Repository API: SDCARD B0h (DPI extension) ----

#include "repo.h"
#include "repo_fs.h"

// parameter 1 = lend, 0 = take back, FFh = only ask; output 1 byte: 0 = the DPI has the card, 1 = the PC has it.
// Errors: 5 BUSY = no PC on the USB, 6 = no SD card, 2 = another parameter.
void repo_sdcard_execute(const repo_req_t *r, repo_res_t *res) {
    uint8_t p = r->param[0];
    if (p == 1) {
        int e = usb_disk_lend();
        if (e == USB_LEND_NO_USB) { res->err_code = REPO_ERR_BUSY; return; }
        if (e == USB_LEND_NO_CARD) { res->err_code = REPO_ERR_FATFS; return; }
    } else if (p == 0) {
        if (lent && usb_disk_write_ago_ms() < PC_WRITE_QUIET_MS) {     // the PC is still writing: later
            res->err_code = REPO_ERR_BUSY;
            return;
        }
        usb_disk_return();
    } else if (p != 0xFF) {
        res->err_code = REPO_ERR_BAD_PARAM;
        return;
    }
    res->data[0] = usb_disk_state();
    res->out_len = 1;
}

// ---- second CDC: the serial line of an emulated card (DSM-1, step 19) ----
//
// TinyUSB runs in the low-priority interrupt of pico_stdio_usb (tud_task); its CDC calls are not safe from the main
// loop meanwhile, and the stdio mutex is private. So the bytes move only inside the USB task: tud_sof_cb (every
// 1 ms, up to 64 bytes each way) fills and empties two rings; the main loop (core 0, same core) uses the rings.

#define RING 1024
static uint8_t rx_ring[RING], tx_ring[RING];
static volatile uint16_t rx_head, rx_tail, tx_head, tx_tail;   // head: written by the producer
// serial_on: above usb_poll

void tud_sof_cb(uint32_t frame_count) {
    (void)frame_count;
    sof_count++;
    while (tud_cdc_n_available(1) && (uint16_t)(rx_head - rx_tail) < RING) {
        uint8_t b;
        if (tud_cdc_n_read(1, &b, 1) != 1) break;
        rx_ring[rx_head % RING] = b;
        __compiler_memory_barrier();
        rx_head++;
        rx_bytes++;
    }
    bool wrote = false;
    while (tx_tail != tx_head && tud_cdc_n_write_available(1)) {
        uint8_t b = tx_ring[tx_tail % RING];
        if (tud_cdc_n_write(1, &b, 1) != 1) break;
        tx_tail++;
        tx_bytes++;
        wrote = true;
    }
    if (wrote) tud_cdc_n_write_flush(1);
}

static const char *serial_owner;

bool usb_serial_claim(const char *who) {
    if (serial_owner && strcmp(serial_owner, who)) return false;
    serial_owner = who;
    return true;
}

const char *usb_serial_owner(void) {
    return serial_owner;
}

static const char *serial_what;

void usb_serial_describe(const char *what) {
    serial_what = what;
}

const char *usb_serial_what(void) {
    return serial_what ? serial_what : serial_owner;
}

void usb_serial_start(void) {
    if (!serial_on) {
        serial_on = true;
        tud_sof_cb_enable(true);
    }
}

int usb_serial_read(void) {
    if (rx_tail == rx_head) return -1;
    uint8_t b = rx_ring[rx_tail % RING];
    __compiler_memory_barrier();
    rx_tail++;
    return b;
}

bool usb_serial_write(uint8_t b) {
    if ((uint16_t)(tx_head - tx_tail) >= RING) return false;
    tx_ring[tx_head % RING] = b;
    __compiler_memory_barrier();
    tx_head++;
    return true;
}

bool usb_serial_connected(void) {
    return tud_cdc_n_connected(1);      // DTR from the terminal on the PC
}

// The magic 1200 Bd reset into BOOTSEL only on the console (interface 0): a terminal on the DSM-1 port may well
// use 1200 Bd (PICO_ENABLE_USB_RESET_VIA_BAUD_RATE=0 takes the SDK one out).
void tud_cdc_line_coding_cb(uint8_t itf, cdc_line_coding_t const *coding) {
    if (itf == 0 && coding->bit_rate == 1200) rom_reset_usb_boot_extra(-1, 0, false);
}

bool usb_pc(void) {
    return tud_mounted();
}
