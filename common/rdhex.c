// The emulated RAM disk as Intel HEX or raw, see rdhex.h. Core 0.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "config.h"
#include "ramdisk.h"
#include "shell.h"
#include "systime.h"
#include "usb.h"
#include "rdhex.h"

#define REC 32u                         // bytes in a data record written
#define IO 512u                         // a piece of a file per step
#define STEPS 4                         // pieces per pass of the main loop

typedef enum { T_NONE, T_WEB_GET, T_WEB_PUT, T_SAVE, T_LOAD, T_VERIFY } transfer_t;

static transfer_t busy;
static bool hex;
static uint32_t t0;

// ---- the HEX text of the RAM disk, line by line ----

static struct {
    uint32_t addr, end;                 // the next data record, the end of the disk
    int bank;                           // the 64 KB bank of the last 04 record
    bool eof;                           // the end record is out
    char line[80];
    uint8_t len, pos;
} g;

static char *hex2(char *p, uint8_t v) {
    static const char d[] = "0123456789ABCDEF";
    *p++ = d[v >> 4];
    *p++ = d[v & 15];
    return p;
}

// one record: type, address field, data
static void make_line(uint8_t type, uint16_t a, const uint8_t *data, uint8_t n) {
    char *p = g.line;
    uint8_t sum = (uint8_t)(n + (a >> 8) + (a & 0xFF) + type);
    *p++ = ':';
    p = hex2(p, n);
    p = hex2(p, (uint8_t)(a >> 8));
    p = hex2(p, (uint8_t)a);
    p = hex2(p, type);
    for (uint8_t i = 0; i < n; i++) {
        p = hex2(p, data[i]);
        sum += data[i];
    }
    p = hex2(p, (uint8_t)(0u - sum));
    *p++ = '\r';
    *p++ = '\n';
    g.len = (uint8_t)(p - g.line);
    g.pos = 0;
}

static bool next_line(void) {
    if (g.addr < g.end) {
        int bank = (int)(g.addr >> 16);
        if (bank != g.bank) {
            uint8_t b[2] = {(uint8_t)(bank >> 8), (uint8_t)bank};
            make_line(4, 0, b, 2);
            g.bank = bank;
            return true;
        }
        uint8_t d[REC];
        uint32_t n = g.end - g.addr < REC ? g.end - g.addr : REC;
        if (ramdisk_read(g.addr, d, n) != (int)n) return false;
        make_line(0, (uint16_t)g.addr, d, (uint8_t)n);
        g.addr += n;
        return true;
    }
    if (g.eof) return false;
    make_line(1, 0, NULL, 0);
    g.eof = true;
    return true;
}

// the length of the HEX text of size bytes from 0 (as next_line makes it)
static uint32_t hex_size(uint32_t size) {
    uint32_t n = 13;                                            // :00000001FF CR LF
    for (uint32_t a = 0; a < size; a += 0x10000) {
        uint32_t k = size - a < 0x10000 ? size - a : 0x10000;
        n += 17 + k / REC * (13 + 2 * REC) + (k % REC ? 13 + 2 * (k % REC) : 0);
    }
    return n;
}

static void gen_start(void) {
    memset(&g, 0, sizeof(g));
    g.end = ramdisk_size();
    g.bank = -1;
}

// the next n bytes of the text at most; 0 = the end, < 0 = the RAM disk could not be read
static int gen_read(uint8_t *buf, uint32_t n) {
    uint32_t out = 0;
    while (out < n) {
        if (g.pos == g.len && !next_line()) {
            if (!g.eof) return -1;
            break;
        }
        uint32_t k = g.len - g.pos;
        if (k > n - out) k = n - out;
        memcpy(buf + out, g.line + g.pos, k);
        g.pos += (uint8_t)k;
        out += k;
    }
    return (int)out;
}

// ---- reading HEX text into the RAM disk (or comparing) ----

static struct {
    char line[528];                     // 1 + 2 x (5 + 255) characters
    uint16_t n;
    bool eof, failed, compare;
    uint32_t lines, ext, records, bytes, lo, hi, diffs, first_diff;
    char err[80];
} p;

static void parse_start(bool compare) {
    memset(&p, 0, sizeof(p));
    p.compare = compare;
    p.lo = UINT32_MAX;
}

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool fail(const char *what) {
    snprintf(p.err, sizeof(p.err), "line %lu: %s", (unsigned long)p.lines, what);
    p.failed = true;
    return false;
}

static bool data_record(uint32_t a, const uint8_t *d, uint8_t n) {
    uint32_t size = ramdisk_size();
    if (a >= size || n > size - a) return fail("beyond the end of the RAM disk");
    if (p.compare) {
        uint8_t now[255];
        if (ramdisk_read(a, now, n) != n) return fail("the RAM disk can not be read");
        for (uint8_t i = 0; i < n; i++) {
            if (now[i] != d[i]) {
                if (!p.diffs) p.first_diff = a + i;
                p.diffs++;
            }
        }
    } else if (ramdisk_write(a, d, n) < 0) {
        return fail(ramdisk_writable() ? "the SD card did not take it" : "the RAM disk is read only");
    }
    if (a < p.lo) p.lo = a;
    if (a + n > p.hi) p.hi = a + n;
    p.records++;
    p.bytes += n;
    return true;
}

static bool record(void) {
    p.lines++;
    while (p.n && (p.line[p.n - 1] == ' ' || p.line[p.n - 1] == '\t')) p.n--;
    if (!p.n || p.line[0] != ':') return true;                  // empty lines and comments are left out
    static uint8_t rec[260];
    if (p.n < 11 || (p.n - 1) % 2) return fail("not an Intel HEX record");
    size_t nb = (p.n - 1) / 2;
    uint8_t sum = 0;
    for (size_t i = 0; i < nb; i++) {
        int h = hexv(p.line[1 + 2 * i]), l = hexv(p.line[2 + 2 * i]);
        if (h < 0 || l < 0) return fail("not an Intel HEX record");
        rec[i] = (uint8_t)(h * 16 + l);
        sum += rec[i];
    }
    if (nb != (size_t)rec[0] + 5) return fail("wrong length");
    if (sum) return fail("wrong checksum");
    uint32_t off = (uint32_t)rec[1] << 8 | rec[2];
    switch (rec[3]) {
    case 0: return data_record(p.ext + off, rec + 4, rec[0]);
    case 1: p.eof = true; return true;
    case 2: p.ext = ((uint32_t)rec[4] << 8 | rec[5]) << 4; return true;
    case 4: p.ext = ((uint32_t)rec[4] << 8 | rec[5]) << 16; return true;
    default: return true;                                       // 03, 05: start addresses
    }
}

static bool parse(const uint8_t *buf, uint32_t n) {
    for (uint32_t i = 0; i < n && !p.failed && !p.eof; i++) {
        char c = (char)buf[i];
        if (c == '\n' || c == '\r') {
            if (p.n && !record()) return false;
            p.n = 0;
        } else if (p.n < sizeof(p.line)) {
            p.line[p.n++] = c;
        } else {
            p.lines++;
            return fail("a line too long");
        }
    }
    return !p.failed;
}

static bool parse_end(void) {
    if (!p.failed && !p.eof && p.n) record();                   // the last line without CR LF
    p.n = 0;
    return !p.failed;
}

// ---- the raw image ----

static uint32_t raw_pos;

static int raw_read(uint8_t *buf, uint32_t n) {
    uint32_t size = ramdisk_size();
    if (raw_pos >= size) return 0;
    int r = ramdisk_read(raw_pos, buf, n);
    if (r > 0) raw_pos += (uint32_t)r;
    return r;
}

static bool raw_put(const uint8_t *buf, uint32_t n) {
    uint32_t size = ramdisk_size();
    if (raw_pos >= size || n > size - raw_pos) {
        snprintf(p.err, sizeof(p.err), "longer than the RAM disk (%lu B)", (unsigned long)size);
        p.failed = true;
        return false;
    }
    if (p.compare) {
        static uint8_t now[IO];
        for (uint32_t i = 0; i < n; i += IO) {
            uint32_t k = n - i < IO ? n - i : IO;
            if (ramdisk_read(raw_pos + i, now, k) != (int)k) {
                snprintf(p.err, sizeof(p.err), "the RAM disk can not be read");
                p.failed = true;
                return false;
            }
            for (uint32_t j = 0; j < k; j++) {
                if (now[j] != buf[i + j]) {
                    if (!p.diffs) p.first_diff = raw_pos + i + j;
                    p.diffs++;
                }
            }
        }
    } else if (ramdisk_write(raw_pos, buf, n) < 0) {
        snprintf(p.err, sizeof(p.err), "%s at %06lX",
                 ramdisk_writable() ? "the SD card did not take it" : "the RAM disk is read only", (unsigned long)raw_pos);
        p.failed = true;
        return false;
    }
    if (raw_pos < p.lo) p.lo = raw_pos;
    raw_pos += n;
    p.hi = raw_pos;
    p.bytes += n;
    return true;
}

// ---- the result ----

static char last[160];
static bool last_bad;                   // failed, or the compare found differences (red on the web)

static void result(const char *what, const char *name, bool ok) {
    uint32_t ms = to_ms_since_boot(get_absolute_time()) - t0;
    if (!ok) {
        snprintf(last, sizeof(last), "%s %s failed: %s", what, name, p.err[0] ? p.err : "the RAM disk can not be read");
    } else if (busy == T_SAVE || busy == T_WEB_GET) {
        snprintf(last, sizeof(last), "%s %s: %lu KB in %lu.%01lu s", what, name, (unsigned long)(ramdisk_size() / 1024),
                 (unsigned long)(ms / 1000), (unsigned long)(ms % 1000 / 100));
    } else if (!p.bytes) {
        snprintf(last, sizeof(last), "%s %s: no data in it", what, name);
    } else if (p.compare) {
        if (p.diffs) {
            snprintf(last, sizeof(last), "%s %s: %lu bytes differ, the first at %06lX (%lu B compared)", what, name,
                     (unsigned long)p.diffs, (unsigned long)p.first_diff, (unsigned long)p.bytes);
        } else {
            snprintf(last, sizeof(last), "%s %s: the same, %lu B at %06lX-%06lX", what, name, (unsigned long)p.bytes,
                     (unsigned long)p.lo, (unsigned long)(p.hi - 1));
        }
    } else {
        snprintf(last, sizeof(last), "%s %s: %lu B at %06lX-%06lX in %lu.%01lu s", what, name, (unsigned long)p.bytes,
                 (unsigned long)p.lo, (unsigned long)(p.hi - 1), (unsigned long)(ms / 1000),
                 (unsigned long)(ms % 1000 / 100));
    }
    last_bad = !ok || (p.compare && p.diffs) || (ok && busy != T_SAVE && busy != T_WEB_GET && !p.bytes);
    config_log("RAM disk: %s", last);
}

// ---- console jobs ----

static FIL f;
static char fname[80];
static uint32_t done_bytes, total_bytes;

static bool is_hex(const char *name) {
    size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".hex");
}

static const char *job_free(void) {
    if (!ramdisk_size()) return "no emulated RAM disk (DPI.INI [card.zrd])";
    if (usb_disk_state() == USB_DISK_PC) return "the SD card is on the PC";
    if (busy) return "another transfer of the RAM disk runs ('ramdisk' shows it)";
    return NULL;
}

static void job_end(bool ok) {
    const char *what = busy == T_SAVE ? "save" : busy == T_LOAD ? "load" : "verify";
    if (busy != T_SAVE) ok = parse_end() && ok;
    if (f_close(&f) != FR_OK && busy == T_SAVE) ok = false;
    if (busy == T_SAVE && !ok) f_unlink(fname);
    if (busy == T_LOAD) ramdisk_flush();
    result(what, fname + 2, ok);
    busy = T_NONE;
}

static void path_of(const char *file, char *out, size_t size) {
    snprintf(out, size, "0:/%s", file[0] == '/' ? file + 1 : file);
}

const char *rdhex_save(const char *file) {
    const char *why = job_free();
    if (why) return why;
    static char name[64];
    if (!file || !file[0]) {                                    // the first free /ZRMD/RDnnn.HEX
        FILINFO d;
        if (f_stat("0:/ZRMD", &d) == FR_NO_FILE) f_mkdir("0:/ZRMD");
        FILINFO fi;
        int i = 0;
        do snprintf(name, sizeof(name), "/ZRMD/RD%03d.HEX", ++i);
        while (i < 999 && (path_of(name, fname, sizeof(fname)), f_stat(fname, &fi) == FR_OK));
        file = name;
    }
    path_of(file, fname, sizeof(fname));
    if (f_open(&f, fname, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return "the file can not be created";
    hex = is_hex(fname);
    gen_start();
    parse_start(false);
    raw_pos = 0;
    done_bytes = 0;
    total_bytes = hex ? hex_size(ramdisk_size()) : ramdisk_size();
    t0 = to_ms_since_boot(get_absolute_time());
    busy = T_SAVE;
    printf("saving the RAM disk to %s ('ramdisk' shows how far)\n", fname + 2);
    return NULL;
}

static const char *start_reading(const char *file, transfer_t kind) {
    const char *why = job_free();
    if (why) return why;
    if (!file || !file[0]) return "which file?";
    if (kind == T_LOAD && !ramdisk_writable()) return "the RAM disk is read only (DPI.INI [card.zrd] readonly)";
    path_of(file, fname, sizeof(fname));
    if (f_open(&f, fname, FA_READ) != FR_OK) return "no such file";
    hex = is_hex(fname);
    parse_start(kind == T_VERIFY);
    raw_pos = 0;
    done_bytes = 0;
    total_bytes = (uint32_t)f_size(&f);
    t0 = to_ms_since_boot(get_absolute_time());
    busy = kind;
    printf("%s %s ('ramdisk' shows how far)\n", kind == T_LOAD ? "loading the RAM disk from" : "comparing the RAM disk with",
           fname + 2);
    return NULL;
}

const char *rdhex_load(const char *file) {
    return start_reading(file, T_LOAD);
}

const char *rdhex_verify(const char *file) {
    return start_reading(file, T_VERIFY);
}

void rdhex_poll(void) {
    if (busy != T_SAVE && busy != T_LOAD && busy != T_VERIFY) return;
    static uint8_t io[IO];
    for (int k = 0; k < STEPS; k++) {
        if (busy == T_SAVE) {
            int n = hex ? gen_read(io, IO) : raw_read(io, IO);
            if (n <= 0) {
                job_end(n == 0);
                return;
            }
            UINT bw = 0;
            if (f_write(&f, io, (UINT)n, &bw) != FR_OK || bw != (UINT)n) {
                snprintf(p.err, sizeof(p.err), "the SD card is full or failed");
                job_end(false);
                return;
            }
            done_bytes += (uint32_t)n;
        } else {
            UINT br = 0;
            if (f_read(&f, io, IO, &br) != FR_OK) {
                snprintf(p.err, sizeof(p.err), "the file can not be read");
                job_end(false);
                return;
            }
            if (!br) {                                          // the end of the file
                job_end(true);
                return;
            }
            bool ok = hex ? parse(io, br) : raw_put(io, br);
            done_bytes += br;
            if (!ok || (hex && p.eof)) {
                job_end(ok);
                return;
            }
        }
    }
}

void rdhex_stop(void) {
    if (busy != T_SAVE && busy != T_LOAD && busy != T_VERIFY) return;
    snprintf(p.err, sizeof(p.err), "stopped at %lu of %lu B of the file", (unsigned long)done_bytes,
             (unsigned long)total_bytes);
    p.failed = true;
    job_end(false);
}

void rdhex_sd_leaving(void) {
    if (busy != T_SAVE && busy != T_LOAD && busy != T_VERIFY) return;
    snprintf(p.err, sizeof(p.err), "the SD card went to the PC");
    p.failed = true;
    job_end(false);
}

bool rdhex_busy(void) {
    return busy != T_NONE;
}

void rdhex_print(void) {
    if (busy == T_SAVE || busy == T_LOAD || busy == T_VERIFY) {
        const char *what = busy == T_SAVE ? "saving to" : busy == T_LOAD ? "loading from" : "comparing with";
        sh_line("job", "%s %s, %lu %% (%lu of %lu KB of the file)", what, fname + 2,
                (unsigned long)(total_bytes ? (uint64_t)done_bytes * 100 / total_bytes : 0),
                (unsigned long)(done_bytes / 1024), (unsigned long)(total_bytes / 1024));
    } else if (busy == T_WEB_GET || busy == T_WEB_PUT) {
        sh_line("job", "%s on the web", busy == T_WEB_GET ? "a download" : "an upload");
    }
    if (last[0]) sh_line("last job", "%s%s%s", last_bad ? sh_red() : sh_green(), last, sh_off());
}

// ---- web ----

static char web_name[40];

static int web_read(void *buf, uint32_t n) {
    int r = hex ? gen_read(buf, n) : raw_read(buf, n);
    return r;                                                   // 0 or less: web.c ends the connection
}

static void web_done(void) {
    bool ok = hex ? g.eof && g.pos == g.len : raw_pos >= ramdisk_size();
    if (!ok) snprintf(p.err, sizeof(p.err), "the browser left, or the RAM disk could not be read");
    result("download", web_name, ok);
    busy = T_NONE;
}

// RD.BIN -> RD.HEX (the name the browser saves)
static void name_for(bool as_hex) {
    const char *img = ramdisk_main_image();
    const char *b = img ? strrchr(img, '/') : NULL;
    snprintf(web_name, sizeof(web_name), "%s", b ? b + 1 : "RAMDISK.BIN");
    char *dot = strrchr(web_name, '.');
    if (dot && strlen(dot) == 4) strcpy(dot, as_hex ? ".HEX" : ".BIN");
    for (char *c = web_name; *c; c++) if (*c == '"' || *c < 0x20) *c = '_';
}

int rdhex_web_get(bool as_hex, web_resp_t *r, const char **msg) {
    *msg = job_free();
    if (*msg) return ramdisk_size() ? 503 : 404;
    *msg = "another download is running";
    if (web_streaming()) return 503;
    hex = as_hex;
    gen_start();
    parse_start(false);
    raw_pos = 0;
    name_for(hex);
    t0 = to_ms_since_boot(get_absolute_time());
    busy = T_WEB_GET;
    r->status = 200;
    r->type = hex ? "text/plain" : "application/octet-stream";
    r->len = hex ? hex_size(ramdisk_size()) : ramdisk_size();
    r->read = web_read;
    r->done = web_done;
    r->filename = web_name;
    return 0;
}

static int web_put(const void *buf, uint32_t n) {
    bool ok = hex ? parse(buf, n) : raw_put(buf, n);
    return ok ? 0 : -1;
}

static void web_put_end(bool ok, web_resp_t *r, char *buf, size_t size) {
    if (hex) ok = parse_end() && ok;
    if (!r && !p.err[0]) snprintf(p.err, sizeof(p.err), "the browser left after %lu B", (unsigned long)p.bytes);
    ramdisk_flush();
    result("upload", web_name, ok && r);
    busy = T_NONE;
    if (!r) return;
    uint32_t ms = to_ms_since_boot(get_absolute_time()) - t0;
    int n;
    if (ok && p.bytes) {
        n = snprintf(buf, size, "{\"ok\":true,\"bytes\":%lu,\"records\":%lu,\"from\":\"%06lX\",\"to\":\"%06lX\",\"ms\":%lu,"
                     "\"crc\":\"%08lX\"}", (unsigned long)p.bytes, (unsigned long)p.records, (unsigned long)p.lo,
                     (unsigned long)(p.hi - 1), (unsigned long)ms, (unsigned long)web_upload_crc());
        r->status = 200;
    } else {
        n = snprintf(buf, size, "{\"error\":\"%s\"}", ok ? "no data in the file" : p.err[0] ? p.err : "failed");
        r->status = ok ? 400 : 422;
    }
    r->type = "application/json";
    r->body = buf;
    r->len = (size_t)n;
}

int rdhex_web_put(const web_req_t *q, bool as_hex, web_resp_t *r, const char **msg) {
    *msg = "Content-Length needed (a chunked body is not taken)";
    if (!q->has_length) return 411;
    *msg = job_free();
    if (*msg) return ramdisk_size() ? 503 : 404;
    *msg = "the RAM disk is read only (DPI.INI [card.zrd] readonly)";
    if (!ramdisk_writable()) return 403;
    *msg = "longer than the RAM disk";
    if (!as_hex && q->content_length > ramdisk_size()) return 413;
    hex = as_hex;
    parse_start(false);
    raw_pos = 0;
    name_for(hex);
    t0 = to_ms_since_boot(get_absolute_time());
    busy = T_WEB_PUT;
    r->put = web_put;
    r->put_end = web_put_end;
    return 0;
}
