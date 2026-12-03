// The web pages of the DPI (2026-10-16): the page itself (firmware/web/index.html, gzip, from tools/web_embed.py)
// and a small JSON API under /api/v1 for it. The page shows what the console shows: a "view" is a console command
// (cards, disk, wifi, ...) whose sh_head/sh_line blocks come as JSON (shell_capture), a "cmd" is any command line,
// its text as the answer. So the web needs no code of its own in the cards.
//
//   GET  /                       the page
//   GET  /api/v1/status          the overview: SAPI, DPI, time, Wi-Fi, SD card, USB, the cards
//   GET  /api/v1/view?cmd=X      blocks of a read-only console command (detail=1: as after 'expert')
//   GET  /api/v1/ports           the port map
//   GET  /api/v1/catalog         the cards the DPI can emulate: in DPI.INI (on, off) or not, ports, RAM ('card list')
//   GET  /api/v1/files?dir=/X    a directory of the SD card (never SECRET.INI); "u":1 = in use (open for writing)
//   GET  /api/v1/file?path=/X/Y  download a file (an image in use: read through its card, sdguard.c)
//   PUT  /api/v1/file?path=/X/Y  upload a file, the body is the file (overwrite=1: replace one that is there)
//   DELETE /api/v1/file?path=/X  delete a file or an empty folder
//   POST /api/v1/rename?from=/X&to=/Y   rename or move a file or a folder
//   POST /api/v1/mkdir?path=/X   a new folder
//   GET  /api/v1/xfer?id=N       the CRC32 of what stream N (header X-Stream) sent: the page checks its download
//   GET  /api/v1/ramdisk         the emulated RAM disk as Intel HEX (format=bin: raw), as the Z80 sees it now
//   PUT  /api/v1/ramdisk         HEX (or format=bin) into it, only the bytes the file has (common/rdhex.c)
//   GET  /api/v1/mem?addr=&len=  the memory of SAPI: JSON for the hex viewer, format=bin|hex a download (DPI-1)
//   PUT  /api/v1/mem?addr=       into the memory of SAPI, raw from addr or Intel HEX (firmware/memweb.h)
//   GET  /api/v1/debug           the light debugger: stopped?, registers (firmware/debug.h; actions by 'debug' cmd)
//   POST /api/v1/cmd             a command line (body), the output as text (expert=1: as after 'expert',
//                                color=1: with the ANSI colours of the console)
//   GET  /api/v1/term?line=&from=   the DPI's own terminal on a serial line: what SAPI sent since from (POST: the
//                                body are keys for SAPI; firmware/term.h)
//
// Every /api call needs the header X-DPI: 1 (a page of another site can not send it without asking first, so it
// can not reset SAPI through the browser of somebody in the network) and, when /DPI/SECRET.INI has [web] password,
// X-Password.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "ff.h"
#include "web.h"
#include "shell.h"
#include "config.h"
#include "devio.h"
#include "benchcheck.h"
#include "dpi_bus.h"
#include "wifi.h"
#include "usb.h"
#include "sdhealth.h"
#include "systime.h"
#include "telnet.h"
#include "commands.h"
#include "repo.h"
#include "web_api.h"
#include "cards.h"
#if defined(DPI_BOARD_DPI1)
#include "sapimem.h"
#endif
#include "dsm1.h"
#include "dsp1.h"
#include "vsys.h"
#include "pmd32.h"
#include "rpd1.h"
#include "ide1.h"
#if defined(DPI_BOARD_DPI1)
#include "fdc.h"
#endif
#include "ramdisk.h"
#include "rdhex.h"
#include "memweb.h"
#include "debug.h"
#include "tape.h"
#include "mcp.h"
#include "sdguard.h"
#include "filecopy.h"
#include "term.h"

extern const unsigned char web_index_gz[];
extern const unsigned int web_index_gz_len;

// ---- JSON into a buffer ----

typedef struct {
    char *b;
    size_t n, size;
} jb_t;

static void jb_raw(jb_t *j, const char *s) {
    size_t l = strlen(s);
    if (j->n + l >= j->size) l = j->size - 1 - j->n;
    memcpy(j->b + j->n, s, l);
    j->n += l;
    j->b[j->n] = 0;
}

static void jb_fmt(jb_t *j, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(j->b + j->n, j->size - j->n, fmt, ap);
    va_end(ap);
    if (r > 0) j->n += (size_t)r < j->size - j->n ? (size_t)r : j->size - 1 - j->n;
}

static void jb_str(jb_t *j, const char *s) {
    jb_raw(j, "\"");
    char e[8];
    for (; s && *s && j->n + 8 < j->size; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            e[0] = '\\';
            e[1] = (char)c;
            e[2] = 0;
            jb_raw(j, e);
        } else if (c < 0x20) {
            snprintf(e, sizeof(e), "\\u%04x", c);
            jb_raw(j, e);
        } else {
            e[0] = (char)c;
            e[1] = 0;
            jb_raw(j, e);
        }
    }
    jb_raw(j, "\"");
}

static void jb_kv(jb_t *j, const char *k, const char *v) {      // "k":"v",
    jb_str(j, k);
    jb_raw(j, ":");
    jb_str(j, v);
}

// ---- /api/v1/status ----

static void status(jb_t *j) {
    static const char *const wifi_names[] = {"starting", "starting", "connecting", "connected", "not connected",
                                             "error", "none"};
    uint32_t up = to_ms_since_boot(get_absolute_time()) / 1000;
    jb_fmt(j, "{\"board\":\"" DPI_BOARD_NAME "\",\"board_ok\":%s,", board_ok() ? "true" : "false");
    jb_fmt(j, "\"fw\":\"" DPI_VERSION_TEXT "\",\"build\":\"%s %s\",\"up\":%lu,\"mhz\":%lu,", __DATE__, __TIME__,
           (unsigned long)up, (unsigned long)(clock_get_hz(clk_sys) / 1000000));
    jb_fmt(j, "\"sapi\":%s,\"vsys\":[%lu,%lu,%lu],", dpi_bus_sapi_running() ? "true" : "false", (unsigned long)vsys_mv(),
           (unsigned long)vsys_min_mv(), (unsigned long)vsys_max_mv());
    uint32_t sec, us;
    systime_local(&sec, &us);
    int y, mo, d;
    systime_civil_from_days((int32_t)(sec / 86400), &y, &mo, &d);
    char t[32];
    snprintf(t, sizeof(t), "%04d-%02d-%02d %02lu:%02lu:%02lu", y, mo, d, (unsigned long)(sec / 3600 % 24),
             (unsigned long)(sec / 60 % 60), (unsigned long)(sec % 60));
    jb_kv(j, "time", t);
    jb_raw(j, ",");
    jb_kv(j, "time_src", systime_source_name(systime_source()));
    uint8_t ws = wifi_state();
    jb_raw(j, ",\"wifi\":{");
    jb_kv(j, "state", ws <= WIFI_NOT_SUPPORTED ? wifi_names[ws] : "?");
    jb_raw(j, ",");
    jb_kv(j, "ssid", wifi_ssid());
    jb_raw(j, ",");
    jb_kv(j, "ip", wifi_ip());
    jb_raw(j, ",");
    jb_kv(j, "host", wifi_host());
    jb_fmt(j, ",\"rssi\":%d},", wifi_rssi());
    bool mounted = commands_sd_mounted(), on_pc = usb_disk_state() == USB_DISK_PC;
    jb_fmt(j, "\"sd\":{\"mounted\":%s,\"on_pc\":%s,\"trouble\":%s,\"errors\":%lu", mounted ? "true" : "false",
           on_pc ? "true" : "false", sd_health_trouble() ? "true" : "false", (unsigned long)sd_health_errors());
    sd_volume_t v;
    if (mounted && !on_pc && !sd_health_trouble() && sd_volume(&v, false)) {
        jb_raw(j, ",");
        jb_kv(j, "label", v.label);
        jb_raw(j, ",");
        jb_kv(j, "type", v.type);
        jb_fmt(j, ",\"size\":%llu", (unsigned long long)v.size);
        if (v.free != UINT64_MAX) jb_fmt(j, ",\"free\":%llu", (unsigned long long)v.free);
    }
    jb_raw(j, "},\"usb\":{");
    jb_fmt(j, "\"pc\":%s,\"port2_open\":%s,", usb_pc() ? "true" : "false", usb_serial_connected() ? "true" : "false");
    jb_kv(j, "port2", usb_serial_what() ? usb_serial_what() : "");
    jb_fmt(j, "},\"telnet\":%u,\"telnet_in\":%s,\"password\":%s,\"problems\":[", telnet_port(),
           telnet_connected() ? "true" : "false", config_password_set() ? "true" : "false");
    for (int i = 0; i < config_problems() && i < CONFIG_PROBLEMS; i++) {     // what did not work (config_problem)
        if (i) jb_raw(j, ",");
        jb_str(j, config_problem_text(i));
    }
#if defined(DPI_BOARD_DPI1)
    int r1n, r1 = sapimem_ram1v_state(&r1n);                         // the RAM-1V emulated (the rack shows it)
    jb_fmt(j, "],\"led\":%d", commands_led());
    jb_fmt(j, ",\"ram1v\":{\"s\":%d,\"n\":%d,\"of\":%d", r1, r1n, SAPIMEM_RAM_PROBES);
    jb_raw(j, "}");
    jb_fmt(j, ",\"problems_n\":%d,\"off\":[", config_problems());
#else
    jb_fmt(j, "],\"problems_n\":%d,\"off\":[", config_problems());
#endif
    for (int i = 0; i < cards_off(); i++) {                          // turned off with enable=0
        jb_raw(j, i ? ",{" : "{");
        jb_kv(j, "name", cards_off_name(i));
        jb_raw(j, ",");
        jb_kv(j, "section", cards_off_section(i));
        jb_fmt(j, ",\"port\":%u}", cards_off_port(i));
    }
    uint8_t lp[4], lc[4];                                            // the lines for the panels of the rack
    uint32_t lb[4];
    int nl = dsm1_lines(lp, lb, lc);                                 // [port, baud, card, ...] (two DSM cards, 2026-10-19)
    jb_fmt(j, "],\"dsm\":{\"tape\":%u,\"lines\":[", dsm1_tape_port());
    for (int i = 0; i < nl; i++) {      // + charset (0 no telnet, 1 binary, 2 UTF-8), XMODEM recognized, a transfer now
        int cs;
        bool xm, bin;
        dsm1_line_state(lp[i], &cs, &xm, &bin);
        jb_fmt(j, "%s[%u,%lu,%u,%d,%d,%d]", i ? "," : "", lp[i], (unsigned long)lb[i], lc[i], cs, xm, bin);
    }
    jb_raw(j, "],\"names\":[");                                    // card k of the lines: its type and number
    for (int k = 0; dsm1_card_name(k); k++) {
        if (k) jb_raw(j, ",");
        jb_str(j, dsm1_card_name(k));
    }
    jb_raw(j, "]},");
    dsp1_lines(lp, lb);                 // [port, baud, charset, XMODEM, a transfer now] of X2 and X3 (2026-10-28)
    jb_raw(j, "\"dsp\":[");
    for (int i = 0; i < 2; i++) {
        int cs;
        bool xm, bin;
        dsp1_line_state(lp[i], &cs, &xm, &bin);
        jb_fmt(j, "%s[%u,%lu,%d,%d,%d]", i ? "," : "", lp[i], (unsigned long)lb[i], cs, xm, bin);
    }
    jb_raw(j, "],\"cards\":[");
    const char *name[24];
    uint8_t first[24];
    int n = devio_cards(name, first, 24);
    for (int i = 0; i < n; i++) {
        jb_raw(j, i ? ",{" : "{");
        jb_kv(j, "name", name[i]);
        jb_fmt(j, ",\"port\":%u%s}", first[i], devio_muted(name[i]) ? ",\"muted\":1" : "");
    }
    jb_raw(j, "],");
    jb_kv(j, "emu", bench_check_emulated());    // the emulated cards against the rack (benchcheck.c)
    jb_raw(j, "}");
}

// ---- /api/v1/files ----

// The rules which paths the network may touch (clean paths, SECRET.INI, open images) are in common/sdguard.c,
// shared with the MCP server, the copy and FTP (2026-11-18).

static bool name_in(const char *name, const char **names, int n) {
    for (int i = 0; i < n; i++) {
        if (!strcasecmp(name, names[i])) return true;
    }
    return false;
}

static int files(jb_t *j, const char *rdir) {
    static char dir[96];
    if (!sdg_clean_path(rdir, dir, sizeof(dir))) return 400;
    if (usb_disk_state() == USB_DISK_PC) return 503;
    static char path[100];
    snprintf(path, sizeof(path), "0:%s", dir);
    static DIR dp;
    static FILINFO fi;
    if (f_opendir(&dp, path) != FR_OK) return 404;
    jb_raw(j, "{");
    jb_kv(j, "dir", dir);
    jb_raw(j, ",\"files\":[");
    bool first = true;
    static FIL probe;
    static char fpath[100 + FF_LFN_BUF];
    // in use: an emulated card has it open for writing (a mounted image), FatFs (FF_FS_LOCK) refuses to open it
    // again, so it can not be downloaded. An open costs about 2 ms (the path from the root again) and the main
    // loop, which also serves the emulated disks, waits meanwhile: trying all 22 files of /PMD32 took 46 ms,
    // close to the 50 ms after which core 1 gives up on core 0. So only the names the cards have open are tried.
    const char *imgs[8];
    int n_imgs = sdg_open_images(imgs, 8);
    bool more = false;
    while (f_readdir(&dp, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & (AM_HID | AM_SYS) || sdg_hidden(dir, fi.fname)) continue;
        if (j->n + 200 >= j->size) {        // the answer is full: the page says that more are there
            more = true;
            break;
        }
        bool in_use = false;
        if (!(fi.fattrib & AM_DIR) && name_in(fi.fname, imgs, n_imgs)) {
            snprintf(fpath, sizeof(fpath), "0:%s/%s", strcmp(dir, "/") ? dir : "", fi.fname);
            FRESULT fr = f_open(&probe, fpath, FA_READ);
            if (fr == FR_OK) f_close(&probe);
            in_use = fr == FR_LOCKED;
        }
        jb_raw(j, first ? "{" : ",{");
        first = false;
        jb_kv(j, "n", fi.fname);
        jb_fmt(j, ",\"s\":%lu,\"d\":%d,\"t\":\"%04d-%02d-%02d %02d:%02d\"%s}", (unsigned long)fi.fsize,
               (fi.fattrib & AM_DIR) ? 1 : 0, 1980 + (fi.fdate >> 9), fi.fdate >> 5 & 15, fi.fdate & 31, fi.ftime >> 11,
               fi.ftime >> 5 & 63, in_use ? ",\"u\":1" : "");
    }
    f_closedir(&dp);
    jb_raw(j, more ? "],\"more\":1}" : "]}");
    return 200;
}

// ---- /api/v1/file: a download, read piece by piece while it is sent (web.c stream) ----

static FIL dl;
static bool dl_open, dl_borrowed;       // borrowed: an image in use, read through its card (sdg_open_read)
static char dl_name[64], dl_path[100];

static uint32_t dl_got;
static int dl_err;                          // why it stopped: FatFs error, 100 = no bytes, -1 = the card went to the PC

static int dl_read(void *buf, uint32_t n) {
    UINT br = 0;
    if (!dl_open) return -1;
    if (usb_disk_state() == USB_DISK_PC || (dl_borrowed && !sdg_still_open(dl_path))) {
        dl_err = -1;                    // the card went to the PC, or the image was ejected meanwhile
        return -1;
    }
    FRESULT fr = f_read(&dl, buf, n, &br);
    if (fr != FR_OK || !br) {
        dl_err = fr != FR_OK ? (int)fr : 100;
        return -1;
    }
    dl_got += br;
    return (int)br;
}

static void dl_done(void) {
    if (!dl_open) return;
    if (dl_got < f_size(&dl)) {
        config_log("web: download of %s stopped at %lu of %lu B (%s %d)", dl_name, (unsigned long)dl_got,
                   (unsigned long)f_size(&dl), dl_err ? "read" : "the client left", dl_err);
    }
    sdg_close_read(&dl, dl_borrowed);
    dl_open = false;
}

// 0 = the stream is set up in r, else the HTTP status (msg: why)
static int download(const char *rpath, web_resp_t *r, const char **msg) {
    static char path[96], dir[96];
    *msg = "bad path";
    if (!sdg_clean_path(rpath, path, sizeof(path))) return 400;
    const char *slash = strrchr(path, '/');
    if (!slash[1]) return 400;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    if (sdg_hidden(dir[0] ? dir : "/", slash + 1)) return 404;
    *msg = "the SD card is on the PC";
    if (usb_disk_state() == USB_DISK_PC) return 503;
    *msg = "another download is running";
    if (web_streaming() || dl_open) return 503;
    snprintf(dl_path, sizeof(dl_path), "0:%s", path);
    FRESULT fr = sdg_open_read(&dl, dl_path, &dl_borrowed);    // an image in use: through its card (2026-12-03)
    if (fr == FR_LOCKED) {
        *msg = "in use: an emulated card has it open (eject it first)";
        return 409;
    }
    *msg = "no such file";
    if (fr != FR_OK) return 404;
    if (sdg_secret_file(&dl)) {
        sdg_close_read(&dl, dl_borrowed);
        return 404;
    }
    if (dl_borrowed) config_log("web: %s downloaded while an emulated card has it open", path);
    dl_open = true;
    dl_got = 0;
    dl_err = 0;
    snprintf(dl_name, sizeof(dl_name), "%s", slash + 1);
    for (char *p = dl_name; *p; p++) if (*p == '"' || *p < 0x20) *p = '_';
    r->status = 200;
    r->type = "application/octet-stream";
    r->len = f_size(&dl);
    r->read = dl_read;
    r->done = dl_done;
    r->filename = dl_name;
    return 0;
}

// ---- PUT /api/v1/file: an upload, written while it comes (web.c upload) ----
// Into a temporary file in the same folder, renamed to the name at the end: an upload that breaks off leaves
// the old file as it was. Not SECRET.INI nor /DPI.INI (also not by another way of writing the path), not a file
// an emulated card has open, an existing one only with overwrite=1.

#define UP_TMP SDG_UPLOAD_TMP
static void json(web_resp_t *r, int status, char *buf, size_t n);
static FIL up;
static bool up_open;
static char up_path[100], up_tmp[100], up_name[64];
static uint32_t up_got, up_t0;
static FRESULT up_err;

static int up_put(const void *buf, uint32_t n) {
    UINT bw = 0;
    if (usb_disk_state() == USB_DISK_PC) up_err = FR_NOT_READY;
    else up_err = f_write(&up, buf, n, &bw);
    if (up_err == FR_OK && bw < n) up_err = FR_DENIED;          // the card is full
    if (up_err != FR_OK) return -1;
    up_got += bw;
    return 0;
}

static void up_end(bool ok, web_resp_t *r, char *buf, size_t size) {
    FRESULT fr = up_open ? f_close(&up) : FR_OK;
    up_open = false;
    if (ok && fr == FR_OK) {
        f_unlink(up_path);                                      // the old one (overwrite was asked for)
        fr = f_rename(up_tmp, up_path);
    }
    if (!ok || fr != FR_OK) f_unlink(up_tmp);
    if (!r) {                                                   // the client went away
        config_log("web: upload of %s broke off after %lu B", up_name, (unsigned long)up_got);
        return;
    }
    jb_t j = {buf, 0, size};
    if (ok && fr == FR_OK) {
        uint32_t ms = to_ms_since_boot(get_absolute_time()) - up_t0;
        config_log("web: %s uploaded, %lu B in %lu ms", up_path + 2, (unsigned long)up_got, (unsigned long)ms);
        jb_raw(&j, "{\"ok\":true,");
        jb_kv(&j, "path", up_path + 2);
        jb_fmt(&j, ",\"size\":%lu,\"ms\":%lu,\"crc\":\"%08lX\"}", (unsigned long)up_got, (unsigned long)ms,
               (unsigned long)web_upload_crc());
        json(r, 200, buf, j.n);
        return;
    }
    if (ok) up_err = fr;
    bool full = up_err == FR_DENIED;
    jb_fmt(&j, "{\"error\":\"%s (FatFs %d)\"}", full ? "the SD card is full" : "writing failed", (int)up_err);
    json(r, full ? 507 : 500, buf, j.n);
}

// 0 = taken (r has put), else the HTTP status (msg: why)
static int upload(const web_req_t *q, const char *rpath, bool overwrite, web_resp_t *r, const char **msg) {
    static char path[96], dir[96];
    *msg = "Content-Length needed (a chunked body is not taken)";
    if (!q->has_length) return 411;
    *msg = "bad path";
    if (!sdg_clean_path(rpath, path, sizeof(path))) return 400;
    const char *slash = strrchr(path, '/');
    if (!slash[1] || sdg_temp_name(slash + 1)) return 400;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    *msg = "this file can not be written from the web";
    if (sdg_hidden(dir[0] ? dir : "/", slash + 1)) return 403;
    *msg = "the SD card is on the PC";
    if (usb_disk_state() == USB_DISK_PC) return 503;
    *msg = "another upload is running";
    if (up_open) return 503;
    snprintf(up_path, sizeof(up_path), "0:%s", path);
    snprintf(up_tmp, sizeof(up_tmp), "0:%s/" UP_TMP, dir);
    static FILINFO fi;
    if (f_stat(up_path, &fi) == FR_OK) {
        *msg = "a folder has this name";
        if (fi.fattrib & AM_DIR) return 409;
        FRESULT fr = f_open(&up, up_path, FA_READ);             // in use, or SECRET.INI under another name
        if (fr == FR_OK) {
            bool secret = sdg_secret_file(&up);
            f_close(&up);
            *msg = "this file can not be written from the web";
            if (secret) return 403;
        }
        *msg = "in use: an emulated card has it open (eject it first)";
        if (fr == FR_LOCKED) return 409;
        *msg = "exists";
        if (!overwrite) return 409;
    }
    *msg = "no such folder";
    FRESULT fr = f_open(&up, up_tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr == FR_NO_PATH) return 404;
    *msg = "the file can not be created";
    if (fr != FR_OK) return 500;
    up_open = true;
    up_got = 0;
    up_err = FR_OK;
    up_t0 = to_ms_since_boot(get_absolute_time());
    snprintf(up_name, sizeof(up_name), "%s", slash + 1);
    r->put = up_put;
    r->put_end = up_end;
    return 0;
}

// ---- delete, rename, a new folder (2026-10-17) ----
// The same guards as the upload: clean paths, never SECRET.INI or /DPI.INI (nor under another name, nor as the
// new name), not the folder /DPI (its files are the configuration), not the temporary file of an upload. A file
// an emulated card has open: FatFs refuses it (FR_LOCKED).

static int fresult_status(FRESULT fr, const char **msg) {
    switch (fr) {
    case FR_OK: return 0;
    case FR_LOCKED: *msg = "in use: an emulated card has it open (eject it first)"; return 409;
    case FR_EXIST: *msg = "exists"; return 409;
    case FR_DENIED: *msg = "the folder is not empty, or the card is full"; return 409;
    case FR_NO_FILE: *msg = "no such file"; return 404;
    case FR_NO_PATH: *msg = "no such folder"; return 404;
    default: *msg = "the SD card failed"; return 500;
    }
}

// a path from the request that may be changed: "0:/..." into fpath; 0 or the HTTP status
static int changeable(const char *rpath, char *fpath, size_t size, const char **msg) {
    static char path[96], dir[96];
    *msg = "bad path";
    if (!sdg_clean_path(rpath, path, sizeof(path))) return 400;
    const char *slash = strrchr(path, '/');
    if (!slash[1] || sdg_temp_name(slash + 1)) return 400;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    *msg = "this can not be changed from the web";
    if (sdg_hidden(dir[0] ? dir : "/", slash + 1) || !strcasecmp(path, "/DPI")) return 403;
    *msg = "the SD card is on the PC";
    if (usb_disk_state() == USB_DISK_PC) return 503;
    *msg = "an upload is running";
    if (up_open) return 503;
    *msg = "a copy is running";
    if (filecopy_busy()) return 503;
    snprintf(fpath, size, "0:%s", path);
    static FIL f;
    if (f_open(&f, fpath, FA_READ) == FR_OK) {                  // SECRET.INI by another name
        bool secret = sdg_secret_file(&f);
        f_close(&f);
        *msg = "this can not be changed from the web";
        if (secret) return 403;
    }
    return 0;
}

static int file_delete(const char *rpath, const char **msg) {
    static char p[100];
    int st = changeable(rpath, p, sizeof(p), msg);
    if (st) return st;
    st = fresult_status(f_unlink(p), msg);
    if (!st) config_log("web: %s deleted", p + 2);
    return st;
}

static int file_rename(const char *rfrom, const char *rto, const char **msg) {
    static char from[100], to[100];
    int st = changeable(rfrom, from, sizeof(from), msg);
    if (!st) st = changeable(rto, to, sizeof(to), msg);
    if (st) return st;
    size_t l = strlen(from);
    *msg = "a folder can not go into itself";
    if (!strncasecmp(to, from, l) && to[l] == '/') return 400;
    static FILINFO fi;
    *msg = "a disk image in this folder is in use by an emulated card: eject it first";
    if (f_stat(from, &fi) == FR_OK && (fi.fattrib & AM_DIR) && sdg_image_under(from)) return 409;
    st = fresult_status(f_rename(from, to), msg);
    if (!st) config_log("web: %s renamed to %s", from + 2, to + 2);
    return st;
}

static int folder_new(const char *rpath, const char **msg) {
    static char p[100];
    int st = changeable(rpath, p, sizeof(p), msg);
    if (st) return st;
    st = fresult_status(f_mkdir(p), msg);
    if (!st) config_log("web: folder %s made", p + 2);
    return st;
}

// ---- /api/v1/copy: a file or a folder copied on the card (common/filecopy.c, 2026-11-18) ----

static int copy_start(const char *rfrom, const char *rto, bool overwrite, const char **msg) {
    static char from[100], dir[96], to[100];
    *msg = "bad path";
    if (!sdg_clean_path(rfrom, from + 2, sizeof(from) - 2) || !strcmp(from + 2, "/")) return 400;
    const char *slash = strrchr(from + 2, '/');
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - (from + 2)), from + 2);
    *msg = "this can not be copied";
    if (sdg_hidden(dir[0] ? dir : "/", slash + 1) || sdg_temp_name(slash + 1)) return 403;
    memcpy(from, "0:", 2);
    static FIL f;
    if (f_open(&f, from, FA_READ) == FR_OK) {                   // SECRET.INI by another name
        bool secret = sdg_secret_file(&f);
        f_close(&f);
        if (secret) return 403;
    }
    int st = changeable(rto, to, sizeof(to), msg);
    if (st) return st;
    return filecopy_start(from, to, overwrite, msg);
}

static void copy_json(jb_t *j) {
    static const char *const names[] = {"idle", "copying", "copying", "verifying", "done", "error"};
    filecopy_info_t i;
    filecopy_info(&i);
    jb_raw(j, "{");
    jb_kv(j, "state", i.state < 6 ? names[i.state] : "?");
    jb_raw(j, ",");
    jb_kv(j, "from", i.from);
    jb_raw(j, ",");
    jb_kv(j, "to", i.to);
    jb_raw(j, ",");
    jb_kv(j, "now", i.now);
    if (i.error) {
        jb_raw(j, ",");
        jb_kv(j, "error", i.error);
    }
    jb_fmt(j, ",\"files\":%lu,\"bytes\":%lu,\"file_bytes\":%lu,\"file_size\":%lu,\"ms\":%lu}", (unsigned long)i.files,
           (unsigned long)i.bytes, (unsigned long)i.file_bytes, (unsigned long)i.file_size, (unsigned long)i.ms);
}

// ---- for the MCP server (mcp.c) ----

size_t web_api_files(const char *dir, char *buf, size_t size, int *status) {
    jb_t j = {buf, 0, size};
    buf[0] = 0;
    *status = files(&j, dir);
    if (*status != 200) {
        j.n = 0;
        jb_raw(&j, *status == 503 ? "the SD card is on the PC" : *status == 404 ? "no such directory" : "bad directory");
    }
    return j.n;
}

// A file of the SD card (never SECRET.INI), up to size - 1 bytes from offset from (negative: that many bytes before
// the end) into out, 0-ended. Uses the FIL of the downloads (no RAM of its own): busy while one runs.
int web_api_read(const char *rpath, int32_t from, char *out, size_t size, size_t *len, uint32_t *total,
                 const char **msg) {
    static char path[96], dir[96], fpath[100];
    *len = 0;
    *total = 0;
    out[0] = 0;
    *msg = "bad path";
    if (!sdg_clean_path(rpath, path, sizeof(path))) return 400;
    const char *slash = strrchr(path, '/');
    if (!slash[1]) return 400;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    *msg = "no such file";
    if (sdg_hidden(dir[0] ? dir : "/", slash + 1)) return 404;
    *msg = "the SD card is on the PC";
    if (usb_disk_state() == USB_DISK_PC) return 503;
    *msg = "a download is running, try again";
    if (web_streaming() || dl_open) return 503;
    snprintf(fpath, sizeof(fpath), "0:%s", path);
    bool borrowed;
    FRESULT fr = sdg_open_read(&dl, fpath, &borrowed);         // an image in use: through its card (2026-12-03)
    if (fr == FR_LOCKED) {
        *msg = "in use: an emulated card has it open (eject it first)";
        return 409;
    }
    *msg = "no such file";
    if (fr != FR_OK) return 404;
    if (sdg_secret_file(&dl)) {
        sdg_close_read(&dl, borrowed);
        return 404;
    }
    uint32_t sz = f_size(&dl), back = from < 0 ? (uint32_t)(-(int64_t)from) : 0;
    uint32_t start = from >= 0 ? (uint32_t)from : back >= sz ? 0 : sz - back;
    UINT got = 0;
    if (start < sz && f_lseek(&dl, start) == FR_OK) f_read(&dl, out, (UINT)(size - 1), &got);
    sdg_close_read(&dl, borrowed);
    out[got] = 0;
    *len = got;
    *total = sz;
    return 0;
}

int web_api_delete(const char *rpath, const char **msg) {
    return file_delete(rpath, msg);
}

// ---- for the MCP server (2026-12-03): write, move, a new folder, the copy ----

// a small file written: through ~DPIUPL.TMP in its folder and renamed (one there replaced, unless a card has it
// open); append: its end grows (a longer file in pieces: the requests of the web are 2 KB). The FIL of the upload,
// free meanwhile (changeable says so).
int web_api_write(const char *rpath, const void *data, size_t len, bool append, const char **msg) {
    static char p[100];
    int st = changeable(rpath, p, sizeof(p), msg);
    if (st) return st;
    static FILINFO fi;
    FRESULT fr = f_stat(p, &fi);
    *msg = "a folder has this name";
    if (fr == FR_OK && (fi.fattrib & AM_DIR)) return 409;
    UINT bw = 0;
    if (append) {
        *msg = "no such file (its first piece goes without append)";
        if (fr != FR_OK) return 404;
        fr = f_open(&up, p, FA_WRITE | FA_OPEN_APPEND);        // in use by a card: FR_LOCKED
        if (fr) return fresult_status(fr, msg);
        fr = f_write(&up, data, (UINT)len, &bw);
        FRESULT fc = f_close(&up);
        if (!fr && bw < len) fr = FR_DENIED;                    // the card is full
        st = fresult_status(fr ? fr : fc, msg);
        if (!st) config_log("mcp: %s: %lu B added", p + 2, (unsigned long)len);
        return st;
    }
    if (fr == FR_OK) {                  // there already: not one a card has open
        fr = f_open(&up, p, FA_READ | FA_WRITE);
        if (fr) return fresult_status(fr, msg);
        f_close(&up);
    }
    const char *slash = strrchr(p, '/');
    snprintf(up_tmp, sizeof(up_tmp), "%.*s/" UP_TMP, (int)(slash - p), p);
    fr = f_open(&up, up_tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr) return fresult_status(fr, msg);
    fr = f_write(&up, data, (UINT)len, &bw);
    FRESULT fc = f_close(&up);
    if (!fr && bw < len) fr = FR_DENIED;
    if (!fr) fr = fc;
    if (!fr) {
        FRESULT fu = f_unlink(p);
        if (fu != FR_OK && fu != FR_NO_FILE) fr = fu;
    }
    if (!fr) fr = f_rename(up_tmp, p);
    if (fr) f_unlink(up_tmp);
    st = fresult_status(fr, msg);
    if (!st) config_log("mcp: %s written, %lu B", p + 2, (unsigned long)len);
    return st;
}

int web_api_rename(const char *from, const char *to, const char **msg) {
    return file_rename(from, to, msg);
}

int web_api_mkdir(const char *rpath, const char **msg) {
    return folder_new(rpath, msg);
}

int web_api_copy(const char *from, const char *to, bool overwrite, const char **msg) {
    return copy_start(from, to, overwrite, msg);
}

static void done_json(jb_t *j, web_resp_t *r, char *buf, int st, const char *msg) {
    if (st) {
        jb_raw(j, "{");
        jb_kv(j, "error", msg);
        jb_raw(j, "}");
    } else {
        jb_raw(j, "{\"ok\":true}");
    }
    json(r, st ? st : 200, buf, j->n);
}

// ---- /api/v1/term: the DPI's own terminal on a serial line (firmware/term.h) ----

// line= which line (term_line), from= the count the page has seen (none: the start of the ring); a POST body are
// keys for SAPI. The answer: the lines, the one taken, what the card sent since from, the new count.
static int term(const web_req_t *q, jb_t *j) {
    char w[32] = "", f[16];
    web_query(q->query, "line", w, sizeof(w));
    serline_t *l = term_line(w);
    const char *err = l ? serline_tap(l) : "no such line";
    if (err) {
        jb_raw(j, "{");
        jb_kv(j, "error", err);
        jb_raw(j, "}");
        return l ? 503 : 404;
    }
    size_t keys = q->body_len ? term_type(q->body, q->body_len) : 0;
    uint32_t from = web_query(q->query, "from", f, sizeof(f)) ? (uint32_t)strtoul(f, NULL, 10) : 0;
    int at = 0;
    jb_raw(j, "{\"lines\":[");
    for (int i = 0; i < serline_count(); i++) {
        if (i) jb_raw(j, ",");
        jb_str(j, serline_get(i)->label);
        if (serline_get(i) == l) at = i + 1;
    }
    jb_fmt(j, "],\"line\":%d,\"text\":", at);
    bool lost;
    j->n += term_json(&from, &lost, j->b + j->n, j->size - j->n - 64);
    jb_fmt(j, ",\"from\":%lu,\"lost\":%s,\"keys\":%u}", (unsigned long)from, lost ? "true" : "false", (unsigned)keys);
    return 200;
}

// ---- the requests ----

// console commands a GET may run: they only show
static const char *const views[] = {"status", "cards", "ports", "bench", "disk", "tape", "ramdisk", "time", "wifi",
                                    "net", "sd", "config", "usb", "sapi", "dpi", "lines", "mem"};

static bool is_view(const char *cmd) {
    for (size_t i = 0; i < sizeof(views) / sizeof(views[0]); i++) {
        if (!strcmp(cmd, views[i])) return true;
    }
    return false;
}

bool web_api_is_view(const char *cmd) {
    return is_view(cmd);
}

static void json(web_resp_t *r, int status, char *buf, size_t n) {
    r->status = status;
    r->type = "application/json";
    r->body = buf;
    r->len = n;
}

static void handler(const web_req_t *q, web_resp_t *r, char *buf, size_t size) {
    jb_t j = {buf, 0, size};
    buf[0] = 0;
    bool get = !strcmp(q->method, "GET"), post = !strcmp(q->method, "POST"), put = q->upload;
    bool del = !strcmp(q->method, "DELETE");
    if (get && (!strcmp(q->path, "/") || !strcmp(q->path, "/index.html"))) {
        r->status = 200;
        r->type = "text/html; charset=utf-8";
        r->body = web_index_gz;
        r->len = web_index_gz_len;
        r->gzip = true;
        return;
    }
    if (!strcmp(q->path, "/mcp") && mcp_enabled()) {           // the MCP server, its own checks (mcp.c)
        mcp_handle(q, r, buf, size);
        return;
    }
    if (strncmp(q->path, "/api/", 5)) return;                   // 404
    if (!q->x_dpi) {
        jb_raw(&j, "{\"error\":\"X-DPI header missing\"}");
        json(r, 403, buf, j.n);
        return;
    }
    if (!config_password_ok(q->password)) {
        jb_raw(&j, "{\"error\":\"password\"}");
        json(r, 401, buf, j.n);
        return;
    }
    char arg[160];
    if (get && !strcmp(q->path, "/api/v1/status")) {
        status(&j);
        json(r, 200, buf, j.n);
    } else if (get && !strcmp(q->path, "/api/v1/view")) {
        web_query(q->query, "cmd", arg, sizeof(arg));
        if (!is_view(arg)) {
            jb_raw(&j, "{\"error\":\"not a view\"}");
            json(r, 400, buf, j.n);
            return;
        }
        char d[4];
        bool detail = web_query(q->query, "detail", d, sizeof(d)) && d[0] == '1';
        json(r, 200, buf, shell_capture(arg, detail, true, false, buf, size));
    } else if (get && !strcmp(q->path, "/api/v1/ports")) {
        json(r, 200, buf, devio_ports_json(buf, size));
    } else if (get && !strcmp(q->path, "/api/v1/catalog")) {
        json(r, 200, buf, cards_catalog_json(buf, size));
    } else if (get && !strcmp(q->path, "/api/v1/files")) {
        if (!web_query(q->query, "dir", arg, sizeof(arg))) snprintf(arg, sizeof(arg), "/");
        int st = files(&j, arg);
        if (st != 200) {
            j.n = 0;
            jb_fmt(&j, "{\"error\":\"%s\"}", st == 503 ? "the SD card is on the PC" : st == 404 ? "no such directory"
                                                                                                 : "bad directory");
        }
        json(r, st, buf, j.n);
    } else if (get && !strcmp(q->path, "/api/v1/file")) {
        web_query(q->query, "path", arg, sizeof(arg));
        const char *msg;
        int st = download(arg, r, &msg);
        if (st) {
            jb_raw(&j, "{");
            jb_kv(&j, "error", msg);
            jb_raw(&j, "}");
            json(r, st, buf, j.n);
        }
    } else if (put && !strcmp(q->path, "/api/v1/file")) {
        web_query(q->query, "path", arg, sizeof(arg));
        char o[4];
        bool overwrite = web_query(q->query, "overwrite", o, sizeof(o)) && o[0] == '1';
        const char *msg;
        int st = upload(q, arg, overwrite, r, &msg);
        if (st) {
            jb_raw(&j, "{");
            jb_kv(&j, "error", msg);
            jb_raw(&j, "}");
            json(r, st, buf, j.n);
        }
    } else if (get && !strcmp(q->path, "/api/v1/xfer")) {
        uint32_t bytes, crc;
        bool complete;
        web_query(q->query, "id", arg, sizeof(arg));
        if (!web_stream_crc((uint32_t)strtoul(arg, NULL, 10), &bytes, &crc, &complete)) {
            jb_raw(&j, "{\"error\":\"another download came after it\"}");
            json(r, 404, buf, j.n);
            return;
        }
        jb_fmt(&j, "{\"id\":%s,\"bytes\":%lu,\"crc\":\"%08lX\",\"complete\":%s}", arg, (unsigned long)bytes,
               (unsigned long)crc, complete ? "true" : "false");
        json(r, 200, buf, j.n);
    } else if ((get || put) && !strcmp(q->path, "/api/v1/ramdisk")) {
        char fmt[8] = "";
        web_query(q->query, "format", fmt, sizeof(fmt));
        bool as_hex = strcasecmp(fmt, "bin") != 0;
        const char *msg;
        int st = get ? rdhex_web_get(as_hex, r, &msg) : rdhex_web_put(q, as_hex, r, &msg);
        if (st) {
            jb_raw(&j, "{");
            jb_kv(&j, "error", msg);
            jb_raw(&j, "}");
            json(r, st, buf, j.n);
        }
    } else if ((get || put) && !strcmp(q->path, "/api/v1/mem")) {
        const char *msg;
        int st = get ? memweb_get(q, r, buf, size, &msg) : memweb_put(q, r, &msg);
        if (st) {
            jb_raw(&j, "{");
            jb_kv(&j, "error", msg);
            jb_raw(&j, "}");
            json(r, st, buf, j.n);
        }
    } else if (get && !strcmp(q->path, "/api/v1/debug")) {
        json(r, 200, buf, debug_json(buf, size));
    } else if (del && !strcmp(q->path, "/api/v1/file")) {
        web_query(q->query, "path", arg, sizeof(arg));
        const char *msg;
        done_json(&j, r, buf, file_delete(arg, &msg), msg);
    } else if (post && !strcmp(q->path, "/api/v1/rename")) {
        static char to[160];
        web_query(q->query, "from", arg, sizeof(arg));
        web_query(q->query, "to", to, sizeof(to));
        const char *msg;
        done_json(&j, r, buf, file_rename(arg, to, &msg), msg);
    } else if (get && !strcmp(q->path, "/api/v1/peek")) {   // a part of a file for the viewer (2026-11-18)
        char v[16];
        web_query(q->query, "path", arg, sizeof(arg));
        int32_t from = web_query(q->query, "from", v, sizeof(v)) ? (int32_t)strtol(v, NULL, 10) : 0;
        size_t want = web_query(q->query, "len", v, sizeof(v)) ? strtoul(v, NULL, 10) : 8192u;
        if (want < 1) want = 1;
        if (want > size - 1) want = size - 1;
        size_t got;
        uint32_t total;
        const char *msg;
        int st = web_api_read(arg, from, buf, want + 1, &got, &total, &msg);
        if (st) {
            done_json(&j, r, buf, st, msg);
        } else {
            r->status = 200;
            r->type = "application/octet-stream";
            r->body = buf;
            r->len = got;
        }
    } else if (post && !strcmp(q->path, "/api/v1/copy")) {
        static char to[160];
        char o[4];
        web_query(q->query, "from", arg, sizeof(arg));
        web_query(q->query, "to", to, sizeof(to));
        bool over = web_query(q->query, "overwrite", o, sizeof(o)) && o[0] == '1';
        const char *msg;
        done_json(&j, r, buf, copy_start(arg, to, over, &msg), msg);
    } else if (get && !strcmp(q->path, "/api/v1/copy")) {
        copy_json(&j);
        json(r, 200, buf, j.n);
    } else if (del && !strcmp(q->path, "/api/v1/copy")) {
        filecopy_stop();
        copy_json(&j);
        json(r, 200, buf, j.n);
    } else if (post && !strcmp(q->path, "/api/v1/mkdir")) {
        web_query(q->query, "path", arg, sizeof(arg));
        const char *msg;
        done_json(&j, r, buf, folder_new(arg, &msg), msg);
    } else if ((get || post) && !strcmp(q->path, "/api/v1/term")) {
        int st = term(q, &j);
        json(r, st, buf, j.n);
    } else if (post && !strcmp(q->path, "/api/v1/cmd")) {
        static char line[256];
        size_t n = q->body_len < sizeof(line) - 1 ? q->body_len : sizeof(line) - 1;
        memcpy(line, q->body, n);
        line[n] = 0;
        char *nl = strpbrk(line, "\r\n");                       // one line
        if (nl) *nl = 0;
        char e[4];
        bool expert = web_query(q->query, "expert", e, sizeof(e)) && e[0] == '1';
        bool color = web_query(q->query, "color", e, sizeof(e)) && e[0] == '1';
        r->status = 200;
        r->type = "text/plain; charset=utf-8";
        r->body = buf;
        r->len = shell_capture(line, expert, false, color, buf, size);
    } else {
        jb_raw(&j, "{\"error\":\"unknown\"}");
        json(r, 404, buf, j.n);
    }
}

void web_api_init(void) {
    char v[16];
    uint32_t port = 80;
    if (config_get("web", "port", v, sizeof(v)) && v[0] && !config_num(v, 65535, &port)) {
        config_problem("DPI.INI [web] port=%s: a port or 0, 80 kept", v);
        port = 80;
    }
    mcp_init();                         // DPI.INI [mcp] (mcp.h)
    if (!port || !config_tcp_port((uint16_t)port, "the web ([web] port)")) return;
    if (!web_init((uint16_t)port, handler)) config_problem("web: port %lu could not be opened", (unsigned long)port);
    else wifi_mdns_http((uint16_t)port);      // announced once Wi-Fi is up
}
