// The memory of SAPI on the web and in the console, see memweb.h

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "web.h"
#include "memweb.h"

#if defined(DPI_BOARD_DPI1)

#include "sapimem.h"
#include "benchtest.h"
#include "debug.h"
#include "cards.h"

#define PIECE 512u                      // a step of a download or an upload
#define MAPPED 1024u                    // sapimem_mapped takes at most 1 KB
#define VIEW_MAX 4096u                  // the hex viewer
#define REC 32u                         // bytes in a data record of a HEX download

static const char *read_raw(int map, uint16_t addr, uint8_t *d, uint32_t n);

const char *memweb_read(int map, uint16_t addr, uint8_t *d, uint32_t n) {
    const char *e = read_raw(map, addr, d, n);
    if (!e) debug_overlay(addr, d, n);              // page 0 of the program, not the debugger's handler
    return e;
}

static const char *read_raw(int map, uint16_t addr, uint8_t *d, uint32_t n) {
    if ((uint32_t)addr + n > 0x10000u) return "beyond FFFFh";
    if (map < 0) return sapimem_read(addr, d, n);
    for (uint32_t done = 0; done < n;) {
        uint32_t k = n - done < MAPPED ? n - done : MAPPED;
        uint8_t seen;
        const char *err;
        for (int tries = 0;; tries++) {         // refused while the Z80 uses the RAM disk (port 63h is its too)
            err = sapimem_mapped((uint8_t)map, (uint16_t)(addr + done), NULL, d + done, k, &seen);
            if (!err || !strstr(err, "RAM disk") || tries >= 20) break;
            dpi_serve_ms(10);                 // the emulated cards go on meanwhile (the stall audit)
        }
        if (err) return err;
        done += k;
    }
    return NULL;
}

static const char *mem_write_raw(int map, uint16_t addr, const uint8_t *d, uint32_t n);

// while the debugger has page 0 (debug.h), its borrowed bytes take the write and the rest goes to SAPI
static const char *mem_write(int map, uint16_t addr, const uint8_t *d, uint32_t n) {
    if (!debug_borrowed(addr, n)) return mem_write_raw(map, addr, d, n);
    debug_write_through(addr, d, n);
    for (uint32_t i = 0; i < n;) {                      // the runs outside the borrowed bytes
        uint32_t j = i;
        while (j < n && debug_borrowed((uint16_t)(addr + j), 1)) j++;
        uint32_t k = j;
        while (k < n && !debug_borrowed((uint16_t)(addr + k), 1)) k++;
        if (k > j) {
            const char *e = mem_write_raw(map, (uint16_t)(addr + j), d + j, k - j);
            if (e) return e;
        }
        i = k;
    }
    return NULL;
}

static const char *mem_write_raw(int map, uint16_t addr, const uint8_t *d, uint32_t n) {
    if ((uint32_t)addr + n > 0x10000u) return "beyond FFFFh";
    if (map < 0) return sapimem_write(addr, d, n);
    static uint8_t back[MAPPED];
    static char msg[48];
    for (uint32_t done = 0; done < n;) {
        uint32_t k = n - done < MAPPED ? n - done : MAPPED;
        uint8_t seen;
        const char *err;
        for (int tries = 0;; tries++) {
            err = sapimem_mapped((uint8_t)map, (uint16_t)(addr + done), d + done, back, k, &seen);
            if (!err || !strstr(err, "RAM disk") || tries >= 20) break;
            dpi_serve_ms(10);                 // the emulated cards go on meanwhile (the stall audit)
        }
        if (err) return err;
        for (uint32_t i = 0; i < k; i++) {
            if (back[i] != d[done + i]) {
                snprintf(msg, sizeof(msg), "%04lXh reads %02X, written %02X", (unsigned long)(addr + done + i),
                         back[i], d[done + i]);
                return msg;
            }
        }
        done += k;
    }
    return NULL;
}

// ---- the parameters ----

static bool params(const web_req_t *q, uint32_t *addr, uint32_t *len, int *map, const char **msg) {
    char v[16];
    *addr = web_query(q->query, "addr", v, sizeof(v)) ? strtoul(v, NULL, 16) : 0;
    *len = web_query(q->query, "len", v, sizeof(v)) ? strtoul(v, NULL, 10) : 0;
    *map = web_query(q->query, "map", v, sizeof(v)) && v[0] ? (int)(strtoul(v, NULL, 16) & 0xC0u) : -1;
    *msg = "addr and len within 0000h-FFFFh";
    return *addr <= 0xFFFFu && *len <= 0x10000u - *addr;
}

static int format_of(const web_req_t *q) {             // 0 JSON, 1 raw, 2 Intel HEX
    char f[8] = "";
    web_query(q->query, "format", f, sizeof(f));
    return !strcasecmp(f, "bin") ? 1 : !strcasecmp(f, "hex") ? 2 : 0;
}

// ---- a download ----

static struct {
    bool busy;
    int map, format;
    uint32_t pos, end;                  // the next byte, the end of the range
    bool eof;                           // HEX: the end record is out
    char line[80];
    uint8_t len, at;
    char name[40];
} g;

static char *hex2(char *p, uint8_t v) {
    static const char d[] = "0123456789ABCDEF";
    *p++ = d[v >> 4];
    *p++ = d[v & 15];
    return p;
}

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
    g.at = 0;
}

static uint32_t hex_size(uint32_t n) {
    return n / REC * (13 + 2 * REC) + (n % REC ? 13 + 2 * (n % REC) : 0) + 13;
}

static int get_read(void *out, uint32_t n) {
    uint8_t *o = out;
    if (g.format == 1) {
        uint32_t k = g.end - g.pos;
        if (k > n) k = n;
        if (k > PIECE) k = PIECE;
        if (!k) return 0;
        if (memweb_read(g.map, (uint16_t)g.pos, o, k)) return -1;
        g.pos += k;
        return (int)k;
    }
    uint32_t done = 0;
    while (done < n) {
        if (g.at == g.len) {
            if (g.pos < g.end) {
                uint8_t d[REC];
                uint32_t k = g.end - g.pos < REC ? g.end - g.pos : REC;
                if (memweb_read(g.map, (uint16_t)g.pos, d, k)) return done ? (int)done : -1;
                make_line(0, (uint16_t)g.pos, d, (uint8_t)k);
                g.pos += k;
            } else if (!g.eof) {
                make_line(1, 0, NULL, 0);
                g.eof = true;
            } else {
                break;
            }
        }
        uint32_t k = g.len - g.at;
        if (k > n - done) k = n - done;
        memcpy(o + done, g.line + g.at, k);
        g.at += (uint8_t)k;
        done += k;
    }
    return (int)done;
}

static void get_done(void) {
    g.busy = false;
}

int memweb_get(const web_req_t *q, web_resp_t *r, char *buf, size_t size, const char **msg) {
    uint32_t addr, len;
    int map;
    if (!params(q, &addr, &len, &map, msg)) return 400;
    if (!len) len = 256;
    int format = format_of(q);
    if (!format) {                                      // the hex viewer: JSON at once
        static uint8_t d[VIEW_MAX];
        *msg = "at most 4096 bytes here (format=bin or hex for more)";
        if (len > VIEW_MAX) return 400;
        if ((*msg = memweb_read(map, (uint16_t)addr, d, len)) != NULL) return 503;
        char ms[4] = "";                                // "": as the Z80 has it
        if (map >= 0) snprintf(ms, sizeof(ms), "%02X", map);
        int n = snprintf(buf, size, "{\"addr\":\"%04lX\",\"len\":%lu,\"map\":\"%s\",\"hex\":\"", (unsigned long)addr,
                         (unsigned long)len, ms);
        char *p = buf + n;
        for (uint32_t i = 0; i < len; i++) p = hex2(p, d[i]);
        p += snprintf(p, size - (size_t)(p - buf), "\"}");
        r->status = 200;
        r->type = "application/json";
        r->body = buf;
        r->len = (size_t)(p - buf);
        return 0;
    }
    *msg = "another download is running";
    if (g.busy || web_streaming()) return 503;
    if (!len) len = 0x10000u - addr;
    memset(&g, 0, sizeof(g));
    g.busy = true;
    g.map = map;
    g.format = format;
    g.pos = addr;
    g.end = addr + len;
    snprintf(g.name, sizeof(g.name), "SAPI_%04lX_%04lX%s.%s", (unsigned long)addr, (unsigned long)(addr + len - 1),
             map < 0 ? "" : map == 0xC0 ? "_CGA" : "_MAP", format == 2 ? "HEX" : "BIN");
    r->status = 200;
    r->type = format == 2 ? "text/plain" : "application/octet-stream";
    r->len = format == 2 ? hex_size(len) : len;
    r->read = get_read;
    r->done = get_done;
    r->filename = g.name;
    return 0;
}

// ---- an upload ----

static struct {
    bool busy, hex, failed, eof;
    int map;
    uint32_t pos;                       // raw: where the next byte goes
    uint8_t stage[PIECE];               // raw: bytes waiting for a write
    uint32_t staged;
    char line[528];                     // HEX: the line so far (1 + 2 x (5 + 255) characters)
    uint16_t n;
    uint32_t lines, bytes, lo, hi, start, t0;
    bool has_start;
    char err[80];
} u;

static bool put_fail(const char *what) {
    if (!u.failed) snprintf(u.err, sizeof(u.err), "%s", what);
    u.failed = true;
    return false;
}

static bool put_bytes(uint32_t a, const uint8_t *d, uint32_t n) {
    if (a + n > 0x10000u) return put_fail("beyond FFFFh");
    const char *err = mem_write(u.map, (uint16_t)a, d, n);
    if (err) return put_fail(err);
    if (a < u.lo) u.lo = a;
    if (a + n > u.hi) u.hi = a + n;
    u.bytes += n;
    return true;
}

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static bool record(void) {
    u.lines++;
    while (u.n && (u.line[u.n - 1] == ' ' || u.line[u.n - 1] == '\t')) u.n--;
    if (!u.n || u.line[0] != ':') return true;          // empty lines and comments are left out
    static uint8_t rec[260];
    static char m[48];
    snprintf(m, sizeof(m), "line %lu: not an Intel HEX record", (unsigned long)u.lines);
    if (u.n < 11 || (u.n - 1) % 2) return put_fail(m);
    size_t nb = (u.n - 1) / 2;
    uint8_t sum = 0;
    for (size_t i = 0; i < nb; i++) {
        int h = hexv(u.line[1 + 2 * i]), l = hexv(u.line[2 + 2 * i]);
        if (h < 0 || l < 0) return put_fail(m);
        rec[i] = (uint8_t)(h * 16 + l);
        sum += rec[i];
    }
    snprintf(m, sizeof(m), "line %lu: wrong length or checksum", (unsigned long)u.lines);
    if (nb != (size_t)rec[0] + 5 || sum) return put_fail(m);
    uint32_t off = (uint32_t)rec[1] << 8 | rec[2];
    switch (rec[3]) {
    case 0: return put_bytes(off, rec + 4, rec[0]);
    case 1: u.eof = true; return true;
    case 2: case 4:                                     // only the first 64 KB: SAPI has 16-bit addresses
        if (rec[0] >= 2 && (rec[4] | rec[5])) return put_fail("addresses beyond 64 KB (record 02/04)");
        return true;
    case 3: case 5:                                     // the start: CS:IP or a linear address, its low 16 bits
        if (rec[0] >= 4) {
            u.start = (uint32_t)rec[6] << 8 | rec[7];
            u.has_start = true;
        }
        return true;
    default: return true;
    }
}

static int put_put(const void *buf, uint32_t n) {
    const uint8_t *b = buf;
    if (!u.hex) {
        for (uint32_t i = 0; i < n && !u.failed;) {
            uint32_t k = PIECE - u.staged < n - i ? PIECE - u.staged : n - i;
            memcpy(u.stage + u.staged, b + i, k);
            u.staged += k;
            i += k;
            if (u.staged == PIECE) {
                put_bytes(u.pos, u.stage, PIECE);
                u.pos += PIECE;
                u.staged = 0;
            }
        }
        return u.failed ? -1 : 0;
    }
    for (uint32_t i = 0; i < n && !u.failed && !u.eof; i++) {
        char c = (char)b[i];
        if (c == '\n' || c == '\r') {
            if (u.n) record();
            u.n = 0;
        } else if (u.n < sizeof(u.line)) {
            u.line[u.n++] = c;
        } else {
            put_fail("a line too long");
        }
    }
    return u.failed ? -1 : 0;
}

static void put_end(bool ok, web_resp_t *r, char *buf, size_t size) {
    if (!u.failed) {
        if (u.hex && !u.eof && u.n) record();           // the last line without CR LF
        if (!u.hex && u.staged) put_bytes(u.pos, u.stage, u.staged);
    }
    u.busy = false;
    if (!r) return;
    ok = ok && !u.failed;
    uint32_t ms = to_ms_since_boot(get_absolute_time()) - u.t0;
    int n;
    if (ok && u.bytes) {
        char st[24] = "";
        if (u.has_start) snprintf(st, sizeof(st), ",\"start\":\"%04lX\"", (unsigned long)u.start);
        n = snprintf(buf, size, "{\"ok\":true,\"bytes\":%lu,\"from\":\"%04lX\",\"to\":\"%04lX\"%s,\"ms\":%lu,"
                     "\"crc\":\"%08lX\"}", (unsigned long)u.bytes, (unsigned long)u.lo, (unsigned long)(u.hi - 1), st,
                     (unsigned long)ms, (unsigned long)web_upload_crc());
        r->status = 200;
    } else {
        n = snprintf(buf, size, "{\"error\":\"%s\"}", ok ? "no data in the file" : u.err[0] ? u.err : "failed");
        r->status = ok ? 400 : 422;
    }
    r->type = "application/json";
    r->body = buf;
    r->len = (size_t)n;
}

int memweb_put(const web_req_t *q, web_resp_t *r, const char **msg) {
    uint32_t addr, len;
    int map;
    if (!params(q, &addr, &len, &map, msg)) return 400;
    *msg = "Content-Length needed (a chunked body is not taken)";
    if (!q->has_length) return 411;
    *msg = "an upload is running";
    if (u.busy) return 503;
    *msg = "a bench test runs";
    if (benchtest_running()) return 503;
    bool hex = format_of(q) == 2;
    *msg = "longer than the memory from addr";
    if (!hex && q->content_length > 0x10000u - addr) return 413;
    memset(&u, 0, sizeof(u));
    u.busy = true;
    u.hex = hex;
    u.map = map;
    u.pos = addr;
    u.lo = UINT32_MAX;
    u.t0 = to_ms_since_boot(get_absolute_time());
    r->put = put_put;
    r->put_end = put_end;
    return 0;
}

#else   // DPI-1L: no memory cycles

const char *memweb_read(int map, uint16_t addr, uint8_t *d, uint32_t n) {
    (void)map, (void)addr, (void)d, (void)n;
    return "only on the DPI-1";
}

int memweb_get(const web_req_t *q, web_resp_t *r, char *buf, size_t size, const char **msg) {
    (void)q, (void)r, (void)buf, (void)size;
    *msg = "only on the DPI-1 (the DPI-1L has no memory cycles)";
    return 501;
}

int memweb_put(const web_req_t *q, web_resp_t *r, const char **msg) {
    (void)q, (void)r;
    *msg = "only on the DPI-1 (the DPI-1L has no memory cycles)";
    return 501;
}

#endif
