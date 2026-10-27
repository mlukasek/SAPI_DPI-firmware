// The real ZRD-1V / ZRMD-1 as bus master: SD card files, compare, the PC line protocol. See zrdhw.h.
// From the steps 10_zrd_read and 11_zrd_write (git tag kroky-01-21), now as jobs of the main loop.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "ff.h"
#include "bm.h"
#include "zrd.h"
#include "config.h"
#include "zrdhw.h"
#include "shell.h"
#include "devio.h"
#include "board.h"
#include "pool.h"
#include "cards.h"

#if defined(DPI_BOARD_DPI1)
#define BM_HINT ""                      // the DPI-1 asks for the bus itself (latch U9)
#else
#define BM_HINT ", JP1/JP2 in BM"       // the DPI-1L: /HOLD and /HLDA only with the jumpers in BM
#endif

#define CHUNK 4096u                     // one step of a job: 8 bus master sessions of 512 B (zrd.c), ~7 ms
#define IDLE_MS 200u                    // the Z80 has not touched the RAM disk for this long
#define GAP_US 1000u                    // the Z80 runs between two sessions
#define RETRY_US 10000u                 // the Z80 uses the RAM disk: look again later
#define BUSY_LIMIT_US 60000000u         // ... but not longer than a minute

typedef enum { J_NONE, J_SAVE, J_LOAD, J_VERIFY } kind_t;

static struct {
    kind_t kind;
    bool hex, eof;
    FIL f;
    char name[80];
    uint32_t start, addr, end;          // RAM disk range (binary files, save)
    uint32_t offset;                    // added to the addresses of a HEX file
    uint32_t ext;                       // upper address bits of HEX records (record 02 or 04)
    uint32_t bytes, crc, t0, next, busy_since, lines, diffs, first_diff;
    int bank;                           // 64 KB bank of the last record written (HEX save)
    // HEX load / verify: the bytes collected for one session, and a record waiting for the next one
    uint32_t pend_addr, pend_n;
    bool held;
    uint32_t held_addr;
    uint8_t held_n, held_data[255];
    // the line reader
    char rbuf[1024];
    UINT rlen, rpos;
} job;

static char last[200];                  // the result of the last job ('ramdisk')
static bool last_bad;                   // it stopped, or the compare found differences (red on the web)

// A chunk, its read back and its HEX lines (32 bytes = 77 characters): 20 KB borrowed from the RAM pool while a job
// or zrddump/zrdput runs (pool.h, 2026-10-19), the RAM disk cache has them the rest of the time.
static uint8_t *buf, *back;
static char *text;

static bool borrow(void) {
    if (buf) return true;
    uint8_t *p = pool_lend("ramdisk save/load/verify", CHUNK * 5u);
    if (!p) return false;
    buf = p;
    back = p + CHUNK;
    text = (char *)(p + 2u * CHUNK);
    return true;
}

static void give_back(void) {
    pool_return(buf);
    buf = back = NULL;
    text = NULL;
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *p, uint32_t n) {
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (int k = 0; k < 8; k++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

// try again later: the Z80 uses the RAM disk, or (DPI-1) it sits in a long WAIT of an emulated card (Repository
// writing the SD card, up to ~5 ms) and cannot give /HLDA meanwhile (seen 1 of 56 saves during DPI PUT, 2026-10-18)
static bool busy_error(const char *err) {
    return err && (strstr(err, "using") != NULL || bm_no_hlda(err));   // DPI-1L words it longer
}

static const char *sd_path(const char *name, char *out, size_t size) {
    snprintf(out, size, "0:/%s", name[0] == '/' ? name + 1 : name);
    return out;
}

static bool is_hex(const char *name) {
    size_t n = strlen(name);
    return n > 4 && !strcasecmp(name + n - 4, ".hex");
}

// ---- jobs ----

// the real card as [bench] names it on its port (ZRD-1V or ZRMD-1, 2026-10-17), else ZRD-1V
static const char *card_name(void) {
    const char *n = devio_bench_name(zrd_base());
    return n && !strncasecmp(n, "ZR", 2) && !strchr(n, '+') ? n : "ZRD-1V";
}

static void finish(const char *err) {
    uint32_t ms = (time_us_32() - job.t0) / 1000u;
    if (job.kind != J_NONE) f_close(&job.f);
    const char *what = job.kind == J_SAVE ? "save" : job.kind == J_LOAD ? "load" : "verify";
    if (err) {
        snprintf(last, sizeof(last), "%s %s stopped at %06lX: %s", what, job.name, (unsigned long)job.addr, err);
    } else if (job.kind == J_VERIFY) {
        int n = snprintf(last, sizeof(last), "verify %s: %lu bytes, %lu differ", job.name, (unsigned long)job.bytes,
                         (unsigned long)job.diffs);
        if (job.diffs) n += snprintf(last + n, sizeof(last) - n, " (first at %06lX)", (unsigned long)job.first_diff);
        snprintf(last + n, sizeof(last) - n, ", %lu ms", (unsigned long)ms);
    } else {
        snprintf(last, sizeof(last), "%s %s: %lu bytes in %lu ms, CRC32 %08lX%s",
                 job.kind == J_SAVE ? "saved to" : "loaded from", job.name, (unsigned long)job.bytes, (unsigned long)ms,
                 (unsigned long)job.crc, job.kind == J_LOAD ? ", every 4 KB read back (reset SAPI if CP/M had another image)" : "");
    }
    last_bad = err || job.diffs;
    config_log("%s: %s", card_name(), last);    // the console, and /DPI/LOG.TXT; 'ramdisk' shows it again
    job.kind = J_NONE;
    give_back();
}

// a bus master session: 1 done, 0 later (the Z80 uses the RAM disk), -1 failed (finish called)
static int session(const char *err) {
    if (err == ZRD_UART_BUSY) {         // as long as it takes: a transfer on DSM-1V goes first (bm.h)
        job.next = time_us_32() + RETRY_US;
        return 0;
    }
    if (busy_error(err)) {
        uint32_t now = time_us_32();
        if (!job.busy_since) job.busy_since = now ? now : 1u;    // not now | 1u: ahead of now, the difference wraps
        else if (now - job.busy_since > BUSY_LIMIT_US) {
            finish(strstr(err, "using") ? "the Z80 has been using the RAM disk for a minute" : err);
            return -1;
        }
        job.next = now + RETRY_US;
        return 0;
    }
    job.busy_since = 0;
    if (err) {
        finish(err);
        return -1;
    }
    job.next = time_us_32() + GAP_US;
    return 1;
}

static char *hex2(char *p, uint8_t v) {
    static const char d[] = "0123456789ABCDEF";
    *p++ = d[v >> 4];
    *p++ = d[v & 15];
    return p;
}

// HEX records of a chunk read from the RAM disk at addr: a 04 record at every new 64 KB bank, 32-byte data records
static uint32_t hex_lines(uint32_t addr, const uint8_t *data, uint32_t n) {
    char *p = text;
    for (uint32_t i = 0; i < n; i += 32) {
        uint32_t a = addr + i, m = n - i < 32 ? n - i : 32;
        int bank = (int)(a >> 16);
        if (bank != job.bank) {
            uint8_t sum = (uint8_t)(2 + 4 + (bank >> 8) + (bank & 0xFF));
            *p++ = ':';
            p = hex2(p, 2);
            p = hex2(p, 0);
            p = hex2(p, 0);
            p = hex2(p, 4);
            p = hex2(p, (uint8_t)(bank >> 8));
            p = hex2(p, (uint8_t)bank);
            p = hex2(p, (uint8_t)(0u - sum));
            *p++ = '\r';
            *p++ = '\n';
            job.bank = bank;
        }
        uint8_t sum = (uint8_t)(m + ((a >> 8) & 0xFF) + (a & 0xFF));
        *p++ = ':';
        p = hex2(p, (uint8_t)m);
        p = hex2(p, (uint8_t)(a >> 8));
        p = hex2(p, (uint8_t)a);
        p = hex2(p, 0);
        for (uint32_t j = 0; j < m; j++) {
            p = hex2(p, data[i + j]);
            sum += data[i + j];
        }
        p = hex2(p, (uint8_t)(0u - sum));
        *p++ = '\r';
        *p++ = '\n';
    }
    return (uint32_t)(p - text);
}

static void step_save(void) {
    uint32_t n = job.end - job.addr < CHUNK ? job.end - job.addr : CHUNK;
    int r = session(zrd_read(job.addr, buf, n, IDLE_MS));
    if (r <= 0) return;
    UINT w = 0;
    const void *out = buf;
    uint32_t len = n;
    if (job.hex) {
        len = hex_lines(job.addr, buf, n);
        out = text;
    }
    if (f_write(&job.f, out, len, &w) != FR_OK || w != len) {
        finish("SD card write failed");
        return;
    }
    job.crc = crc32_update(job.crc, buf, n);
    job.addr += n;
    job.bytes += n;
    if (job.addr >= job.end) {
        if (job.hex) f_write(&job.f, ":00000001FF\r\n", 13, &w);
        finish(NULL);
    }
}

// write (load) or compare (verify) n bytes at addr; 1 done, 0 later, -1 failed
static int put_chunk(uint32_t addr, const uint8_t *data, uint32_t n) {
    if (job.kind == J_LOAD) {
        int r = session(zrd_write(addr, data, n, IDLE_MS));
        if (r <= 0) return r;
    }
    int r = session(zrd_read(addr, back, n, IDLE_MS));
    if (r <= 0) return r;                       // a write that is retried is simply done again
    for (uint32_t i = 0; i < n; i++) {
        if (back[i] != data[i]) {
            if (job.kind == J_LOAD) {
                job.addr = addr + i;
                finish("read back differs (is it the right port" BM_HINT "?)");
                return -1;
            }
            if (!job.diffs) job.first_diff = addr + i;
            job.diffs++;
        }
    }
    job.crc = crc32_update(job.crc, data, n);
    job.bytes += n;
    return 1;
}

static void step_load_bin(void) {
    uint32_t n = job.end - job.addr < CHUNK ? job.end - job.addr : CHUNK;
    UINT got = 0;
    if (f_lseek(&job.f, job.addr - job.offset) != FR_OK || f_read(&job.f, buf, n, &got) != FR_OK || got != n) {
        finish("SD card read failed");
        return;
    }
    if (put_chunk(job.addr, buf, n) <= 0) return;
    job.addr += n;
    if (job.addr >= job.end) finish(NULL);
}

static bool read_line(char *line, size_t size) {
    size_t n = 0;
    for (;;) {
        if (job.rpos >= job.rlen) {
            job.rpos = 0;
            if (f_read(&job.f, job.rbuf, sizeof(job.rbuf), &job.rlen) != FR_OK || job.rlen == 0) {
                line[n] = 0;
                return n > 0;
            }
        }
        char c = job.rbuf[job.rpos++];
        if (c == '\n') break;
        if (c != '\r' && n < size - 1) line[n++] = c;
    }
    line[n] = 0;
    return true;
}

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    c |= 0x20;
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

// the next data record into held; false: none any more (end of file or record 01) or an error (finish called)
static bool next_record(void) {
    static char line[600];
    static uint8_t rec[260];
    while (!job.eof && read_line(line, sizeof(line))) {
        job.lines++;
        if (line[0] != ':') continue;
        size_t len = strlen(line);
        if (len < 11 || (len - 1) % 2) goto bad;
        size_t nb = (len - 1) / 2;
        uint8_t sum = 0;
        for (size_t i = 0; i < nb; i++) {
            int h = hexv(line[1 + 2 * i]), l = hexv(line[2 + 2 * i]);
            if (h < 0 || l < 0) goto bad;
            rec[i] = (uint8_t)(h * 16 + l);
            sum += rec[i];
        }
        if (sum || nb != (size_t)rec[0] + 5) goto bad;
        uint32_t off = (uint32_t)rec[1] << 8 | rec[2];
        switch (rec[3]) {
        case 0:
            job.held_addr = job.offset + job.ext + off;
            job.held_n = rec[0];
            memcpy(job.held_data, rec + 4, rec[0]);
            if (job.held_addr >= ZRD_SIZE || rec[0] > ZRD_SIZE - job.held_addr) {
                job.addr = job.held_addr;
                finish("a record beyond the 4 MB of the RAM disk");
                return false;
            }
            job.held = true;
            return true;
        case 1:
            job.eof = true;
            return false;
        case 2:
            job.ext = ((uint32_t)rec[4] << 8 | rec[5]) << 4;    // extended segment address
            break;
        case 4:
            job.ext = ((uint32_t)rec[4] << 8 | rec[5]) << 16;   // extended linear address
            break;
        default:
            break;                                              // 03, 05: start addresses, nothing to load
        }
        continue;
bad:
        {
            static char msg[48];
            snprintf(msg, sizeof(msg), "line %lu is not an Intel HEX record", (unsigned long)job.lines);
            finish(msg);
            return false;
        }
    }
    job.eof = true;
    return false;
}

// HEX load / verify: collect contiguous records into buf, one session when it is full or the next record does not
// continue it
static void step_hex(void) {
    for (int k = 0; k < 256; k++) {
        if (!job.held && !next_record()) {
            if (job.kind == J_NONE) return;                     // an error, finished
            if (job.pend_n) {
                job.addr = job.pend_addr;
                if (put_chunk(job.pend_addr, buf, job.pend_n) <= 0) return;
                job.pend_n = 0;
            }
            finish(NULL);
            return;
        }
        if (job.pend_n && (job.held_addr != job.pend_addr + job.pend_n || job.pend_n + job.held_n > CHUNK)) {
            job.addr = job.pend_addr;
            if (put_chunk(job.pend_addr, buf, job.pend_n) <= 0) return;   // the held record waits
            job.pend_n = 0;
            return;
        }
        if (!job.pend_n) job.pend_addr = job.held_addr;
        memcpy(buf + job.pend_n, job.held_data, job.held_n);
        job.pend_n += job.held_n;
        job.held = false;
    }
}

void zrdhw_poll(void) {
    if (job.kind == J_NONE || (int32_t)(time_us_32() - job.next) < 0) return;
    if (job.kind == J_SAVE) step_save();
    else if (job.hex) step_hex();
    else step_load_bin();
}

// ---- console ----

static bool start(kind_t kind, const char *name, uint32_t addr, uint32_t len) {
    if (job.kind != J_NONE) {
        printf("a job is running ('ramdisk' shows it, 'ramdisk stop' stops it)\n");
        return false;
    }
    char path[90];
    sd_path(name, path, sizeof(path));
    memset(&job, 0, sizeof(job));
    if (kind == J_SAVE) {
        char dir[90];
        snprintf(dir, sizeof(dir), "%s", path);
        char *slash = strrchr(dir, '/');
        if (slash && slash > dir + 3) {
            *slash = 0;
            f_mkdir(dir);
        }
    }
    FRESULT fr = f_open(&job.f, path, kind == J_SAVE ? (FA_WRITE | FA_CREATE_ALWAYS) : FA_READ);
    if (fr != FR_OK) {
        printf("%s: FatFs error %d\n", path, fr);
        return false;
    }
    if (!borrow()) {
        f_close(&job.f);
        printf("no 20 KB of RAM for the job now ('mem'), try again\n");
        return false;
    }
    snprintf(job.name, sizeof(job.name), "%s", path + 2);
    job.kind = kind;
    job.hex = is_hex(name);
    job.bank = -1;
    job.t0 = job.next = time_us_32();
    if (kind == J_SAVE) {
        job.start = job.addr = addr;
        job.end = addr + len;
    } else if (job.hex) {
        job.offset = addr;
    } else {
        uint32_t size = (uint32_t)f_size(&job.f);
        if (!size || addr >= ZRD_SIZE || size > ZRD_SIZE - addr) {
            printf("%s: %lu bytes from %06lX do not fit into the 4 MB\n", job.name, (unsigned long)size,
                   (unsigned long)addr);
            f_close(&job.f);
            job.kind = J_NONE;
            give_back();
            return false;
        }
        job.offset = addr;
        job.start = job.addr = addr;
        job.end = addr + size;
    }
    printf("%s %s %s, the job runs in the background ('ramdisk' shows the progress)\n",
           kind == J_SAVE ? "saving the RAM disk to" : kind == J_LOAD ? "loading the RAM disk from" : "comparing with",
           job.hex ? "Intel HEX" : "binary", job.name);
    return true;
}

bool zrdhw_busy(void) {
    return job.kind != J_NONE || last[0];
}

bool zrdhw_running(void) {
    return job.kind != J_NONE;
}

const char *zrdhw_last(bool *bad) {
    if (bad) *bad = last_bad;
    return last;
}

void zrdhw_print(void) {
    zrd_shadow_t s = zrd_shadow();
    sh_head(card_name(), "%02Xh-%02Xh, the real card (bus master" BM_HINT ")", zrd_base(), zrd_base() + 3);
    if (job.kind != J_NONE) {
        char of[24] = "";
        if (job.end) snprintf(of, sizeof(of), " of %lu", (unsigned long)(job.end - job.start));
        sh_line("job", "%s %s, %lu%s B, %lu s%s", job.kind == J_SAVE ? "saving to" : job.kind == J_LOAD ?
                "loading" : "comparing with", job.name, (unsigned long)job.bytes, of,
                (unsigned long)((time_us_32() - job.t0) / 1000000u),
                job.busy_since ? ", waiting: the Z80 uses the RAM disk" : "");
    } else {
        sh_line("job", "none");
    }
    if (last[0]) sh_line("last job", "%s%s%s", last_bad ? sh_red() : sh_green(), last, sh_off());
    if (s.accesses) {
        sh_line("Z80", "%lu accesses, the last %lu ms ago", (unsigned long)s.accesses,
                (unsigned long)((time_us_32() - s.last_access_us) / 1000u));
    }
    if (sh_detail()) {
        char r[3][4];
        snprintf(r[0], sizeof(r[0]), s.known61 ? "%02X" : "?", s.r61);
        snprintf(r[1], sizeof(r[1]), s.known62 ? "%02X" : "?", s.r62);
        snprintf(r[2], sizeof(r[2]), s.known63 ? "%02X" : "?", s.r63);
        sh_line("registers", "61h %s, 62h %s, 63h %s as the Z80 left them (+%u accesses to 60h)", r[0], r[1], r[2],
                s.n60);
        bm_times_t t = bm_last_times();
        sh_line("bus", "/HOLD -> /HLDA %lu ns, held %lu us, released in %lu ns", (unsigned long)t.grant_ns,
                (unsigned long)(t.held_ns / 1000u), (unsigned long)t.release_ns);
        bm_wait_stats_t w = bm_wait_stats();
        sh_line("waits", "no /HLDA: %lu times got the bus later, %lu gave up; serial line busy: %lu waits, longest "
                "%lu us", (unsigned long)w.retried_ok, (unsigned long)w.gave_up, (unsigned long)w.quiet_waits,
                (unsigned long)w.quiet_max_us);
    }
}

static uint32_t hexnum(const char *s, bool *ok) {
    char *e;
    uint32_t v = (uint32_t)strtoul(s, &e, 16);
    *ok = *s && (!*e || *e == 'h' || *e == 'H');
    return v;
}

// a session that waits while the Z80 uses the RAM disk (up to 5 s): the PC protocol and single cycles
static const char *retry(const char *(*fn)(uint32_t, uint8_t *, uint32_t, uint32_t), uint32_t addr, uint8_t *p,
                         uint32_t n) {
    const char *err = NULL;
    for (int i = 0; i < 500; i++) {
        err = fn(addr, p, n, IDLE_MS);
        if (!busy_error(err)) return err;
        // serve a Z80 that waits for core 0 (else it never lets go): bm_hold_refused only, not dpi_serve_ms, whose
        // cards_poll would run a job of zrdhw_poll that shares (and may give back) buf (review 2026-10-27)
        absolute_time_t end = make_timeout_time_ms(10);
        while (!time_reached(end)) bm_hold_refused();
    }
    return err;
}

static const char *write_fn(uint32_t addr, uint8_t *p, uint32_t n, uint32_t idle) {
    return zrd_write(addr, p, n, idle);
}

static const char *read_fn(uint32_t addr, uint8_t *p, uint32_t n, uint32_t idle) {
    return zrd_read(addr, p, n, idle);
}

// zrddump <addr> <len>: "<addr 6 hex> <up to 32 bytes as hex> <sum mod 256>" lines, then END (tools/zrd.py)
static void dump(const char *a1, const char *a2) {
    bool ok1 = false, ok2 = false;
    uint32_t addr = a1 ? hexnum(a1, &ok1) : 0, len = a2 ? hexnum(a2, &ok2) : 0;
    if (!ok1 || !ok2 || addr >= ZRD_SIZE || len > ZRD_SIZE - addr) {
        printf("usage: zrddump <addr> <len>  (hex, within 4 MB)\n");
        return;
    }
    static char line[96];
    while (len) {
        uint32_t n = len < CHUNK ? len : CHUNK;
        const char *err = retry(read_fn, addr, buf, n);
        if (err) {
            printf("ERROR %06lX %s\n", (unsigned long)addr, err);
            return;
        }
        for (uint32_t i = 0; i < n; i += 32) {
            uint32_t m = n - i < 32 ? n - i : 32;
            char *p = line + snprintf(line, sizeof(line), "%06lX ", (unsigned long)(addr + i));
            uint8_t sum = 0;
            for (uint32_t j = 0; j < m; j++) {
                p = hex2(p, buf[i + j]);
                sum += buf[i + j];
            }
            *p++ = ' ';
            p = hex2(p, sum);
            *p++ = '\n';
            *p = 0;
            fputs(line, stdout);
        }
        addr += n;
        len -= n;
    }
    printf("END\n");
}

// zrdput <addr> <hex bytes> <sum mod 256>: write up to 256 bytes, read back; one answer line, OK or ERR (tools/zrd.py)
static void put(const char *a1, const char *a2, const char *a3) {
    bool ok1 = false, ok3 = false;
    uint32_t addr = a1 ? hexnum(a1, &ok1) : 0;
    uint32_t want = a3 ? hexnum(a3, &ok3) : 0;
    size_t hl = a2 ? strlen(a2) : 0;
    if (!ok1 || !ok3 || !hl || hl % 2 || hl > 512) {
        printf("ERR usage\n");
        return;
    }
    uint8_t sum = 0;
    for (size_t i = 0; i < hl / 2; i++) {
        int h = hexv(a2[2 * i]), l = hexv(a2[2 * i + 1]);
        if (h < 0 || l < 0) {
            printf("ERR hex\n");
            return;
        }
        buf[i] = (uint8_t)(h * 16 + l);
        sum += buf[i];
    }
    uint32_t n = (uint32_t)(hl / 2);
    if (sum != (uint8_t)want || addr >= ZRD_SIZE || n > ZRD_SIZE - addr) {
        printf("ERR checksum or address\n");
        return;
    }
    const char *err = retry(write_fn, addr, buf, n);
    if (!err) err = retry(read_fn, addr, back, n);
    if (!err && memcmp(buf, back, n)) err = "verify failed";
    if (err) printf("ERR %s\n", err);
    else printf("OK %06lX\n", (unsigned long)addr);
}

// bus in <port> [charge], bus out <port> <value>; a charge: D0-D7 charged to it just before the read (bm_in_charged)
static void cycle(bool out, const char *a1, const char *a2) {
    bool ok1 = false, ok2 = !out || a2, charged = !out && a2;
    uint32_t port = a1 ? hexnum(a1, &ok1) : 0, v = a2 ? hexnum(a2, &ok2) : 0;
    if (!ok1 || !ok2 || port > 0xFF || v > 0xFF) {
        printf("usage: bus in <port> [charge], bus out <port> <value>  (hex)\n");
        return;
    }
    if (bm_port_emulated((uint8_t)port)) {
        printf("%02lXh is a port of an emulated card: the DPI would answer itself\n", (unsigned long)port);
        return;
    }
    const char *err = bm_begin_retry(2000);
    uint8_t r = 0;
    if (!err) {
        if (out) bm_out((uint8_t)port, (uint8_t)v);
        else r = charged ? bm_in_charged((uint8_t)port, (uint8_t)v) : bm_in((uint8_t)port);
        err = bm_end();
    }
    if (err) printf("bus master: %s\n", err);
    else if (out) printf("port %02lX: wrote %02lX\n", (unsigned long)port, (unsigned long)v);
    else if (charged) printf("port %02lX: %02X (the bus charged to %02lX)\n", (unsigned long)port, r, (unsigned long)v);
    else printf("port %02lX: %02X\n", (unsigned long)port, r);
}

bool zrdhw_command(const char *cmd, char *a1, char *a2, char *a3) {
    bool ok1 = false, ok2 = false;
    if (!strcmp(cmd, "zrdhw")) {
        if (a1 && !strcmp(a1, "stop") && job.kind != J_NONE) finish("stopped from the console");
        zrdhw_print();
    } else if (!strcmp(cmd, "zrdsave")) {
        static char name[64];
        uint32_t addr = 0, len = ZRD_SIZE;
        if (a2) {
            addr = hexnum(a2, &ok1);
            len = a3 ? hexnum(a3, &ok2) : 0;
            if (!ok1 || !ok2 || !len || addr >= ZRD_SIZE || len > ZRD_SIZE - addr) {
                printf("usage: ramdisk save [file] [addr len]  (hex, within 4 MB)\n");
                return true;
            }
        }
        if (a1) {
            snprintf(name, sizeof(name), "%s", a1);
        } else {                                        // the first free /ZRMD/ZRDnnn.BIN
            FILINFO fi;
            for (int n = 0; n < 1000; n++) {
                snprintf(name, sizeof(name), "0:/ZRMD/ZRD%03d.BIN", n);
                if (f_stat(name, &fi) != FR_OK) break;
            }
            memmove(name, name + 2, strlen(name + 2) + 1);
        }
        start(J_SAVE, name, addr, len);
    } else if (!strcmp(cmd, "zrdload") || !strcmp(cmd, "zrdverify")) {
        uint32_t addr = a2 ? hexnum(a2, &ok1) : 0;
        if (!a1 || (a2 && (!ok1 || addr >= ZRD_SIZE))) {
            printf("usage: ramdisk %s <file> [addr]  (.hex: added to its addresses)\n", cmd + 3);
            return true;
        }
        start(cmd[3] == 'l' ? J_LOAD : J_VERIFY, a1, addr, 0);
    } else if (!strcmp(cmd, "zrddump")) {
        bool mine = !buf;               // a job may have them already
        if (borrow()) dump(a1, a2);
        else printf("ERROR no RAM now ('mem')\n");
        if (mine) give_back();
    } else if (!strcmp(cmd, "zrdput")) {
        bool mine = !buf;
        if (borrow()) put(a1, a2, a3);
        else printf("ERR no RAM now ('mem')\n");
        if (mine) give_back();
    } else if (!strcmp(cmd, "bmin") || !strcmp(cmd, "bmout")) {
        cycle(cmd[2] == 'o', a1, a2);
    } else {
        return false;
    }
    return true;
}

void zrdhw_init(void) {
    char v[16];
    uint32_t n;
    bm_init();
    if (config_get("bus", "zrd_port", v, sizeof(v))) {
        if (config_num(v, 0xFC, &n) && !(n & 3)) zrd_set_base((uint8_t)n);
        else config_problem("DPI.INI [bus] zrd_port=%s: a multiple of 4, 60h kept", v);
    }
}

void zrdhw_sd_leaving(void) {
    if (job.kind != J_NONE) finish("the SD card went to the PC");
}
