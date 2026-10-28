// The printer LST:, see printer.h. Core 1 puts the bytes into a ring, core 0 writes the jobs to the SD card.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "ff.h"
#include "config.h"
#include "koi8.h"
#include "serline.h"
#include "shell.h"
#include "systime.h"
#include "usb.h"
#include "printer.h"

#define SECTION   "printer"
#define DIR       "/PRINT"
#define RING      1024u                 // the Z80 prints ~20 kB/s at most: 50 ms of a stalled main loop
                                        // (static RAM is taken from the heap, which FatFs and TCP need)

static volatile int16_t cap_port = -1;  // -1 = off
static uint8_t ring[RING];
static volatile uint32_t head, lost;    // head: core 1
static volatile uint32_t tail;          // core 0

static bool to_file = true, utf8 = true, has_line;
static uint32_t pause_ms = 5000;
static serline_t line;

static bool job, file_open, file_failed;
static FIL f;
static char name[40], last_name[40];
static uint32_t last_ms, sync_ms, jobs, job_bytes, all_bytes;
static uint8_t out[128];
static uint32_t out_n;

void __not_in_flash_func(printer_cycle)(uint8_t port, uint8_t data) {
    if (port != cap_port) return;
    uint32_t h = head;
    if (h - tail >= RING) {             // tail read without a barrier: at worst one byte is counted as lost early
        lost++;
        return;
    }
    ring[h % RING] = data;
    __dmb();
    head = h + 1;
}

void printer_set(int port) {
    cap_port = (int16_t)(port < 0 ? -1 : port & 0xFF);
}

void printer_init(void) {
    char v[48];
    uint32_t n;
    if (config_get(SECTION, "port", v, sizeof(v)) && v[0] && !sh_is(v, "off") && !sh_is(v, "none")) {
        if (config_num(v, 255, &n)) printer_set((int)n);
        else config_problem("DPI.INI [printer] port=%s: a port (03h) or off", v);
    }
    if (config_get(SECTION, "file", v, sizeof(v))) to_file = !(v[0] == '0' || sh_is(v, "off") || sh_is(v, "no"));
    if (config_get(SECTION, "pause", v, sizeof(v))) {
        if (config_num(v, 3600, &n) && n) pause_ms = n * 1000u;
        else config_problem("DPI.INI [printer] pause=%s: seconds, 1 to 3600", v);
    }
    if (config_get(SECTION, "charset", v, sizeof(v))) utf8 = !sh_is(v, "raw");
    if (config_get(SECTION, "line", v, sizeof(v)) && v[0] && !sh_is(v, "none")) {
        serline_open(&line, SECTION, "line", v, "printer LST:");
        serline_set_xmodem(&line, false);     // print jobs, never a transfer
        if (config_get(SECTION, "line_charset", v, sizeof(v))) serline_charset(&line, SECTION, "line_charset", v);
        has_line = true;
    }
    if (cap_port >= 0) config_log("printer: port %02Xh%s", cap_port, to_file ? ", jobs into " DIR : "");
}

static void file_close(void) {
    if (!file_open) return;
    f_close(&f);
    file_open = false;
}

static void flush(void) {
    if (!out_n) return;
    if (!file_open && !file_failed && to_file && usb_disk_state() != USB_DISK_PC) {
        FILINFO fi;
        FRESULT r = f_stat(DIR, &fi);
        if (r == FR_NO_FILE) r = f_mkdir(DIR);
        if (r == FR_OK) r = f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS);
        if (r == FR_OK) {
            file_open = true;
            snprintf(last_name, sizeof(last_name), "%s", name);
        } else {
            file_failed = true;         // this job goes only to the line; the next one tries again
            config_log("printer: %s not written (FatFs %d)", name, (int)r);
        }
    }
    if (file_open) {
        UINT w;
        if (f_write(&f, out, out_n, &w) != FR_OK || w != out_n) {
            config_log("printer: %s cut (SD card)", name);
            file_close();
            file_failed = true;
        }
    }
    out_n = 0;
}

static void put(uint8_t b) {
    if (out_n == sizeof(out)) flush();
    out[out_n++] = b;
}

static void job_start(void) {
    uint32_t sec, us;
    systime_local(&sec, &us);
    int y, mo, d;
    systime_civil_from_days((int32_t)(sec / 86400), &y, &mo, &d);
    snprintf(name, sizeof(name), DIR "/LST-%04d%02d%02d-%02lu%02lu%02lu.TXT", y, mo, d,
             (unsigned long)(sec / 3600 % 24), (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    job = true;
    file_failed = !to_file;
    job_bytes = 0;
    jobs++;
}

static void job_end(void) {
    flush();
    if (file_open) config_log("printer: %s, %lu bytes", name, (unsigned long)job_bytes);
    file_close();
    job = false;
}

void printer_poll(void) {
    if (has_line) {
        serline_poll(&line);
        while (serline_read(&line) >= 0) {}     // nothing comes back from a printer
    }
    uint32_t now = to_ms_since_boot(get_absolute_time());
    uint32_t h = head;
    __dmb();
    if (h != tail) {
        if (!job) job_start();
        for (; tail != h; tail++) {
            uint8_t b = ring[tail % RING];
            job_bytes++;
            all_bytes++;
            if (has_line) serline_write(&line, b);
            if (file_failed) continue;
            if (!utf8 || (b && b < 0x80)) {
                if (b || !utf8) put(b);         // NUL is padding for a printer, not text
            } else if (b) {
                uint8_t k[2] = {b, 0};
                char u[8];
                size_t n = koi8_to_utf8(k, u, sizeof(u));
                for (size_t i = 0; i < n; i++) put((uint8_t)u[i]);
            }
        }
        last_ms = now;
    }
    if (!job) return;
    if (now - last_ms > pause_ms) {
        job_end();
    } else if (now - sync_ms > 1000) {          // a restart of the DPI loses one second of a job at most
        sync_ms = now;
        flush();
        if (file_open) f_sync(&f);
    }
}

void printer_sd_leaving(void) {
    flush();
    file_close();
    file_failed = true;                 // the rest of this job: only the line
}

void printer_print(void) {
    if (cap_port < 0) {
        sh_head("Printer", "LST: off ([printer] port=03h in DPI.INI, or 'printer on')");
        return;
    }
    sh_head("Printer", "LST: the Z80 writes to %02Xh (ECMON: JPR port P2), the DPI listens", cap_port);
    sh_line("now", "%s", job ? (file_open ? name : "printing (no file)") : "waiting");
    sh_line("jobs", "%lu since the start, %lu bytes%s", (unsigned long)jobs, (unsigned long)all_bytes,
            lost ? " (some lost: the SD card was slow)" : "");
    sh_line("file", "%s", !to_file ? "off (file=0)" : last_name[0] ? last_name : DIR "/LST-<date>-<time>.TXT");
    sh_line("format", "%s, a job ends after %lu s without a character", utf8 ? "UTF-8 (from KOI-8cs2)" : "raw bytes",
            (unsigned long)(pause_ms / 1000));
    if (has_line) {
        char s[64];
        serline_side(&line, s, sizeof(s));
        sh_line("live", "%s", s);
    }
}
