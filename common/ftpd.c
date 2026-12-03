/*
 * Copyright (c) 2002 Florian Schulze.
 * Modified by Mikes21 (Unicard), Martin Lukasek (Unicard mk4, 2026-11) and for the DPI (2026-11-18).
 * All rights reserved.
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions
 * are met:
 *
 * 1. Redistributions of source code must retain the above copyright
 *    notice, this list of conditions and the following disclaimer.
 * 2. Redistributions in binary form must reproduce the above copyright
 *    notice, this list of conditions and the following disclaimer in the
 *    documentation and/or other materials provided with the distribution.
 * 3. Neither the name of the authors nor the names of the contributors
 *    may be used to endorse or promote products derived from this software
 *    without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE AUTHORS AND CONTRIBUTORS ``AS IS'' AND
 * ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED.  IN NO EVENT SHALL THE AUTHORS OR CONTRIBUTORS BE LIABLE
 * FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
 * DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
 * OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
 * HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
 * LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
 * OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
 * SUCH DAMAGE.
 */

// The FTP server of the DPI, see ftpd.h. From the FTP server of Unicard mk4 (unicard-mk4 fw/src/ftpd.c and vfs.c:
// Florian Schulze, Philipp Toelke, Mikes21, Martin Lukasek; BSD), changed for the Pico:
// - lwIP runs its callbacks in an interrupt of core 0 (pico_cyw43_arch_lwip_threadsafe_background): they only copy
//   bytes and set flags. Commands, the SD card and the answers are in ftpd_poll() from the main loop; every tcp_*
//   call there is under cyw43_arch_lwip_begin/end, the SD card outside of it (as common/web.c).
// - Two sessions, static; the buffers of a transfer are pages lent from the pool (pool_lend) for its time. Data go
//   out without a copy (the lwIP heap of 16 KB is shared with telnet and NET): a byte of the ring is used again
//   only after the client acknowledged it, the pages go back only when nothing of them is in lwIP any more.
// - Paths only absolute ("0:/..."): the Repository API uses the current directory of FatFs (repo_fs.c).
// - The rules of the web (sdguard.c), STOR into a temporary file, UTF-8 names (FF_LFN_UNICODE 2).
// - Against Unicard (its docs/vyvoj.md, FTP, known bugs): a data connection that never comes or stalls ends after
//   30 s; an answer that does not fit is never dropped, the session closes instead.
// - 2026-12-03 (after Unicard mk3b c118a7b and a0e0a1f): a session in QUIT whose answers the client does not take
//   ends after 10 s; an image an emulated card has open can be read (RETR) through the card (sdguard.c); MLSD,
//   MLST and MFMT (Total Commander, FileZilla: exact times, the time of a file kept on upload); MDTM in UTC.

#include <ctype.h>
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "lwip/tcp.h"
#include "ff.h"
#include "ftpd.h"
#include "sdguard.h"
#include "pool.h"
#include "config.h"
#include "usb.h"
#include "shell.h"
#include "systime.h"

#define STEP       4096u                // bytes from or to the SD card per step of the main loop (2026-12-03: 2 KB
                                        // -> 4 KB, with the 16 KB ring RETR 710 -> 1010 KB/s, STOR 940 -> 1100
                                        // KB/s; 8 KB no faster)
#define LIST_STEP  16                   // directory entries per step
#define LIST_LINE  (80 + FF_LFN_BUF)    // the longest line of LIST
#define IN_RING    256u                 // bytes of commands not yet taken (lwIP -> main loop), a power of 2
#define LINE       200                  // a command line
#define OUT_MAX    512                  // answers waiting for room in TCP
#define PASV_FIRST 50000u               // passive data ports 50000-50019
#define PASV_PORTS 20u
#define IDLE_MS    600000u              // a session without a command and a transfer is closed (as Unicard)
#define STALL_MS   30000u               // a data connection that does not come or does not move
#define QUIT_MS    10000u               // QUIT, the answers not taken by the client: the connection aborted
#define PAGES_OUT  4                    // RETR, LIST: 16 KB (2026-12-03, was 8 KB: more data in flight)
#define PAGES_IN   4                    // STOR: 16 KB, more than the TCP window (11.7 KB): tcp_recved after f_write

enum { S_FREE, S_USER, S_IDLE, S_LIST, S_NLST, S_MLSD, S_RETR, S_STOR };
#define TRANSFER(s) ((s)->state >= S_LIST)

typedef struct {                        // lent from the pool for one transfer
    FIL f;
    DIR d;
    FILINFO one;                        // LIST of a single file
    char target[SDG_PATH_MAX + 4];      // STOR: the name at the end ("0:/...")
    char tmp[SDG_PATH_MAX + 4];         // STOR: the temporary file while it comes ("" = written in place)
    bool borrowed;                      // RETR: f is a copy of the FIL of a card (sdg_open_read), target its path
    uint32_t size;                      // of buf
    uint8_t buf[];                      // a ring: RETR, LIST [acked, filled); STOR [rx_r, rx_w)
} xfer_t;

typedef struct {
    volatile uint8_t state;
    struct tcp_pcb *volatile pcb;       // the control connection (NULL: lwIP freed it)
    volatile bool closed;               // the client closed it, or it failed
    char in[IN_RING];
    volatile uint32_t in_w, in_r;       // lwIP writes, the main loop reads
    struct pbuf *pend;                  // received, not yet all in the ring (take_input), under the lwIP lock
    uint16_t pend_off;
    char line[LINE];
    uint16_t linelen;
    uint8_t iac;
    bool overflow, greet, logged, quit, have_from;
    char out[OUT_MAX];
    uint16_t out_n;
    char cwd[SDG_PATH_MAX + 2];
    char from[SDG_PATH_MAX + 4];        // RNFR ("0:/...")
    uint32_t rest;
    ip_addr_t peer, local;
    // the data connection
    struct tcp_pcb *listen;             // PASV, EPSV
    struct tcp_pcb *volatile data;
    volatile bool data_up, data_fin, data_err;
    bool passive, port_set;
    ip_addr_t port_ip;
    uint16_t port_port, pasv_port;
    // the transfer
    xfer_t *x;
    bool eof, file_open, dir_open, single;
    uint32_t filled, queued;            // RETR, LIST: into the ring, to TCP
    volatile uint32_t acked;            // RETR, LIST: acknowledged by the client (lwIP)
    volatile uint32_t rx_w;             // STOR: in the ring (lwIP)
    uint32_t rx_r;                      // STOR: written to the card
    uint32_t bytes, t0, last_ms, quit_ms;
    char name[48];                      // of the transfer, for the log and 'ftp'
} session_t;

static session_t ses[FTPD_SESSIONS];
static uint16_t port;
static struct tcp_pcb *listen_pcb;
static uint32_t pasv_next;
static uint32_t n_logins, n_bad, n_busy, n_sent, n_got;
static uint32_t step_us_max, cmd_us_max;    // the longest step of a transfer and the longest commands, in a pass
static uint64_t bytes_sent, bytes_got;

static uint32_t now_ms(void) {
    return to_ms_since_boot(get_absolute_time());
}

// t is older than ms before now; signed: a command may set t after the main loop took now (2026-11-18: every
// transfer "stalled" at once)
static bool older(uint32_t now, uint32_t t, uint32_t ms) {
    return (int32_t)(now - t) > (int32_t)ms;
}

static void lock(void) {
    cyw43_arch_lwip_begin();
}

static void unlock(void) {
    cyw43_arch_lwip_end();
}

// ---- lwIP context: only bytes and flags ----

// into the ring what fits of the segment received (lwIP context or under its lock); the window opens by as much
static void take_input(session_t *s) {
    struct pbuf *p = s->pend;
    if (!p) return;
    uint32_t room = IN_RING - (s->in_w - s->in_r), left = p->tot_len - s->pend_off, n = left < room ? left : room;
    uint32_t at = s->in_w & (IN_RING - 1), first = IN_RING - at < n ? IN_RING - at : n;
    pbuf_copy_partial(p, s->in + at, (u16_t)first, s->pend_off);
    if (n > first) pbuf_copy_partial(p, s->in, (u16_t)(n - first), (u16_t)(s->pend_off + first));
    s->in_w += n;
    s->pend_off = (uint16_t)(s->pend_off + n);
    if (n && s->pcb) tcp_recved(s->pcb, (u16_t)n);
    if (s->pend_off >= p->tot_len) {
        pbuf_free(p);
        s->pend = NULL;
    }
}

static err_t ctl_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    session_t *s = arg;
    if (!s) {
        if (p) {
            tcp_recved(pcb, p->tot_len);
            pbuf_free(p);
        }
        return ERR_OK;
    }
    if (!p || err != ERR_OK) {
        if (p) pbuf_free(p);
        s->closed = true;
        return ERR_OK;
    }
    if (s->pend) return ERR_MEM;        // one is still being taken: lwIP keeps this one and gives it again
    s->pend = p;                        // 2026-12-03: a segment longer than the ring (many commands at once) was
    s->pend_off = 0;                    // refused for ever before (ERR_MEM), the session stood still
    take_input(s);
    return ERR_OK;
}

static void ctl_err(void *arg, err_t err) {
    (void)err;
    session_t *s = arg;
    if (!s) return;
    s->pcb = NULL;                      // freed by lwIP
    s->closed = true;
}

static err_t ctl_accept(void *arg, struct tcp_pcb *pcb, err_t err) {
    (void)arg;
    if (err != ERR_OK || !pcb) return ERR_VAL;
    session_t *s = NULL;
    for (int i = 0; i < FTPD_SESSIONS && !s; i++) {
        if (ses[i].state == S_FREE) s = &ses[i];
    }
    if (!s) {
        static const char busy[] = "421 Too many sessions, try again later.\r\n";
        n_busy++;
        tcp_write(pcb, busy, sizeof(busy) - 1, TCP_WRITE_FLAG_COPY);
        tcp_output(pcb);
        if (tcp_close(pcb) != ERR_OK) {
            tcp_abort(pcb);
            return ERR_ABRT;
        }
        return ERR_OK;
    }
    memset(s, 0, sizeof(*s));
    s->pcb = pcb;
    s->peer = pcb->remote_ip;
    s->local = pcb->local_ip;
    strcpy(s->cwd, "/");
    s->greet = true;
    s->last_ms = now_ms();
    ip_set_option(pcb, SOF_KEEPALIVE);  // a client gone without a FIN (switched off) is found
    pcb->keep_idle = 60000;
    pcb->keep_intvl = 10000;
    tcp_arg(pcb, s);
    tcp_recv(pcb, ctl_recv);
    tcp_err(pcb, ctl_err);
    s->state = S_USER;                  // last: from now on the main loop has it
    return ERR_OK;
}

static err_t data_recv(void *arg, struct tcp_pcb *pcb, struct pbuf *p, err_t err) {
    session_t *s = arg;
    if (!s || err != ERR_OK) {
        if (p) pbuf_free(p);
        return ERR_OK;
    }
    if (!p) {
        s->data_fin = true;
        return ERR_OK;
    }
    if (s->state != S_STOR || !s->x) {  // data where none are expected: dropped
        tcp_recved(pcb, p->tot_len);
        pbuf_free(p);
        return ERR_OK;
    }
    xfer_t *x = s->x;
    uint32_t n = p->tot_len;
    if (n > x->size - (s->rx_w - s->rx_r)) return ERR_MEM;     // can not happen: the ring is bigger than the window
    uint32_t w = s->rx_w % x->size, first = x->size - w < n ? x->size - w : n;
    pbuf_copy_partial(p, x->buf + w, (u16_t)first, 0);
    if (n > first) pbuf_copy_partial(p, x->buf, (u16_t)(n - first), (u16_t)first);
    s->rx_w += n;
    pbuf_free(p);
    return ERR_OK;                      // tcp_recved once the SD card has it (main loop)
}

static err_t data_sent(void *arg, struct tcp_pcb *pcb, u16_t len) {
    (void)pcb;
    session_t *s = arg;
    if (s) s->acked += len;
    return ERR_OK;
}

static void data_err(void *arg, err_t err) {
    (void)err;
    session_t *s = arg;
    if (!s) return;
    s->data = NULL;
    s->data_err = true;
}

// a passive connection came, or an active one is up
static err_t data_connected(void *arg, struct tcp_pcb *pcb, err_t err) {
    session_t *s = arg;
    if (!s || err != ERR_OK) return ERR_VAL;
    if (s->data_up || (s->passive && !ip_addr_eq(&pcb->remote_ip, &s->peer))) {
        tcp_abort(pcb);                 // only one, and only from the client of the session (FTP bounce)
        return ERR_ABRT;
    }
    s->data = pcb;
    tcp_arg(pcb, s);
    tcp_recv(pcb, data_recv);
    tcp_sent(pcb, data_sent);
    tcp_err(pcb, data_err);
    tcp_nagle_disable(pcb);
    s->data_up = true;
    return ERR_OK;
}

// ---- answers ----

static void flush(session_t *s) {
    if (!s->out_n) return;
    lock();
    struct tcp_pcb *pcb = s->pcb;
    if (pcb) {
        u16_t room = tcp_sndbuf(pcb), n = s->out_n < room ? s->out_n : room;
        if (n && tcp_write(pcb, s->out, n, TCP_WRITE_FLAG_COPY) == ERR_OK) {
            memmove(s->out, s->out + n, s->out_n - n);
            s->out_n -= n;
            tcp_output(pcb);
        }
    } else {
        s->out_n = 0;
    }
    unlock();
}

static void reply(session_t *s, const char *fmt, ...) {
    static char b[LINE + 120];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(b, sizeof(b) - 2, fmt, ap);
    va_end(ap);
    if (n < 0) return;
    if (n > (int)sizeof(b) - 3) n = (int)sizeof(b) - 3;
    b[n++] = '\r';
    b[n++] = '\n';
    if (s->out_n + n > OUT_MAX) {       // the client does not read its answers: the session ends (Unicard dropped it)
        s->closed = true;
        return;
    }
    memcpy(s->out + s->out_n, b, (size_t)n);
    s->out_n += (uint16_t)n;
    flush(s);
}

// ---- the data connection ----

static void data_close(session_t *s, bool hard) {
    lock();
    if (s->listen) {
        tcp_arg(s->listen, NULL);
        tcp_accept(s->listen, NULL);
        tcp_close(s->listen);
        s->listen = NULL;
    }
    struct tcp_pcb *d = s->data;
    if (d) {
        tcp_arg(d, NULL);
        tcp_recv(d, NULL);
        tcp_sent(d, NULL);
        tcp_err(d, NULL);
        if (hard || tcp_close(d) != ERR_OK) tcp_abort(d);
        s->data = NULL;
    }
    unlock();
    s->data_up = s->data_fin = s->data_err = false;
    s->passive = s->port_set = false;
}

static void xfer_end(session_t *s) {    // files closed, the temporary file away, the pages back
    if (s->x) {
        if (s->file_open) sdg_close_read(&s->x->f, s->x->borrowed);    // f_close; never a borrowed FIL
        if (s->dir_open) f_closedir(&s->x->d);
        if (s->x->tmp[0] && s->state == S_STOR) f_unlink(s->x->tmp);
        pool_return(s->x);
        s->x = NULL;
    }
    s->file_open = s->dir_open = false;
}

static void transfer_stop(session_t *s, const char *msg) {
    data_close(s, true);                // first: lwIP lets go of the ring
    xfer_end(s);
    s->state = S_IDLE;
    if (msg) reply(s, "%s", msg);
}

static bool pasv_open(session_t *s) {
    data_close(s, true);
    bool ok = false;
    lock();
    struct tcp_pcb *l = tcp_new();
    if (l) {
        for (uint32_t i = 0; i < PASV_PORTS && !ok; i++) {
            uint16_t p = (uint16_t)(PASV_FIRST + pasv_next++ % PASV_PORTS);
            if (tcp_bind(l, IP_ADDR_ANY, p) == ERR_OK) {
                s->pasv_port = p;
                ok = true;
            }
        }
        struct tcp_pcb *ll = ok ? tcp_listen_with_backlog(l, 1) : NULL;
        if (ll) {
            s->listen = ll;
            tcp_arg(ll, s);
            tcp_accept(ll, data_connected);
        } else {
            tcp_close(l);
            ok = false;
        }
    }
    unlock();
    s->passive = ok;
    return ok;
}

// before a transfer: passive is ready, or connect to the PORT of the client
static bool data_open(session_t *s) {
    if (s->passive) return s->listen || s->data_up;
    if (!s->port_set) return false;
    bool ok = false;
    lock();
    struct tcp_pcb *d = tcp_new();
    if (d) {
        tcp_arg(d, s);
        tcp_err(d, data_err);
        s->data = d;
        ok = tcp_connect(d, &s->port_ip, s->port_port, data_connected) == ERR_OK;
        if (!ok) {
            s->data = NULL;
            tcp_abort(d);
        }
    }
    unlock();
    return ok;
}

// the pages of a transfer; false: answered, the data connection closed
static bool xfer_begin(session_t *s, int pages) {
    s->x = pool_lend("ftp", (uint32_t)pages * POOL_PAGE);
    if (!s->x) {
        data_close(s, true);
        reply(s, "451 No memory just now (the RAM disk is busy), try again.");
        return false;
    }
    s->x->size = (uint32_t)pages * POOL_PAGE - (uint32_t)offsetof(xfer_t, buf);
    s->x->size -= s->x->size % 512u;    // STOR writes whole sectors from the ring
    s->x->tmp[0] = 0;
    s->x->borrowed = false;
    lock();                             // the callbacks may look at these
    s->filled = s->queued = 0;
    s->acked = 0;
    s->rx_w = 0;
    s->rx_r = 0;
    unlock();
    s->eof = s->single = false;
    s->bytes = 0;
    s->t0 = s->last_ms = now_ms();
    return true;
}

// ---- paths ----

// the absolute path of a command argument: from the root ("/a/b") or the current directory, "." and ".." resolved,
// repeated slashes merged (Unicard vfs_path); then the rules of sdguard; out "0:/a/b"; false = refuse
static bool resolve(session_t *s, const char *arg, char *out, size_t size) {
    static char p[SDG_PATH_MAX + 2], c[SDG_PATH_MAX + 2];
    const char *a = arg;
    size_t n;
    strcpy(p, *a == '/' ? "/" : s->cwd);
    n = strlen(p);
    while (*a) {
        while (*a == '/') a++;
        if (!*a) break;
        const char *e = a;
        while (*e && *e != '/') e++;
        size_t len = (size_t)(e - a);
        if (len == 1 && a[0] == '.') {
            // nothing
        } else if (len == 2 && a[0] == '.' && a[1] == '.') {
            while (n > 1 && p[n - 1] != '/') n--;
            if (n > 1) n--;
            p[n] = 0;
        } else {
            if (n + (n > 1) + len + 1 > sizeof(p) - 1) return false;
            if (n > 1) p[n++] = '/';
            memcpy(p + n, a, len);
            n += len;
            p[n] = 0;
        }
        a = e;
    }
    if (!sdg_clean_path(p, c, sizeof(c))) return false;
    snprintf(out, size, "0:%s", c);
    return true;
}

// "0:/A/B": B is hidden in /A, or a temporary file
static bool hidden_path(const char *fpath) {
    const char *path = fpath + 2, *slash = strrchr(path, '/');
    static char dir[SDG_PATH_MAX + 2];
    if (!slash || !slash[1]) return false;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - path), path);
    return sdg_hidden(dir[0] ? dir : "/", slash + 1) || sdg_temp_name(slash + 1);
}

static bool is_root(const char *fpath) {
    return !strcmp(fpath, "0:/");
}

static bool is_dpi(const char *fpath) {             // the folder of the configuration stays where it is
    return !strcasecmp(fpath, "0:/DPI");
}

// an existing entry (not hidden): its FILINFO; the root has none
static bool entry(const char *fpath, FILINFO *fi) {
    if (is_root(fpath) || hidden_path(fpath)) return false;
    return f_stat(fpath, fi) == FR_OK && !(fi->fattrib & (AM_HID | AM_SYS));
}

static bool secret(const char *fpath) {             // SECRET.INI by another name
    static FIL f;
    if (f_open(&f, fpath, FA_READ) != FR_OK) return false;
    bool s = sdg_secret_file(&f);
    f_close(&f);
    return s;
}

static const char *fr_reply(FRESULT fr) {
    switch (fr) {
    case FR_LOCKED: return "450 In use: an emulated card has it open (eject it first).";
    case FR_EXIST: return "550 It exists already.";
    case FR_DENIED: return "550 Not possible (a folder that is not empty, or the card is full).";
    case FR_NO_FILE:
    case FR_NO_PATH: return "550 No such file or folder.";
    default: return "451 The SD card failed.";
    }
}

static const char *base(const char *fpath) {
    const char *b = strrchr(fpath, '/');
    return b ? b + 1 : fpath;
}

static void set_name(session_t *s, const char *fpath) {
    snprintf(s->name, sizeof(s->name), "%s", fpath + 2);
}

// ---- times ----

// FAT date and time (local) into seconds since 1970, local; a date of 0 (none) as 1.1.1980
static uint32_t fat_secs(WORD d, WORD t) {
    if (!(d >> 5 & 15) || !(d & 31)) d = 1 << 5 | 1;
    return (uint32_t)systime_days_from_civil(1980 + (d >> 9), d >> 5 & 15, d & 31) * 86400u + (t >> 11) * 3600u +
           (t >> 5 & 63) * 60u + 2u * (t & 31);
}

// "YYYYMMDDHHMMSS" in UTC of a FAT time: MDTM, MLSD and MLST want UTC (RFC 3659; until 2026-12-03 MDTM gave the
// local time, Total Commander and FileZilla then showed the files an hour off); LIST stays local, as usual
static void utc_stamp(char *out, WORD d, WORD t) {
    uint32_t local = fat_secs(d, t), utc = local - (uint32_t)systime_utc_offset(local);
    utc = local - (uint32_t)systime_utc_offset(utc);        // again: right also next to a change of summer time
    int y, m, dd;
    systime_civil_from_days((int32_t)(utc / 86400u), &y, &m, &dd);
    uint32_t r = utc % 86400u;
    snprintf(out, 16, "%04d%02d%02d%02lu%02lu%02lu", y, m, dd, (unsigned long)(r / 3600u), (unsigned long)(r / 60u % 60u),
             (unsigned long)(r % 60u));
}

// the facts of MLSD and MLST
static int facts(char *out, size_t size, const FILINFO *fi) {
    char t[16];
    utc_stamp(t, fi->fdate, fi->ftime);
    if (fi->fattrib & AM_DIR) return snprintf(out, size, "type=dir;modify=%s;", t);
    return snprintf(out, size, "type=file;size=%lu;modify=%s;", (unsigned long)fi->fsize, t);
}

// MFMT: FatFs writes the time of a changed file when it closes it, from get_fattime(). f_utime is off (FF_USE_CHMOD
// 0 in the FatFs of the submodule), so the build wraps get_fattime (firmware/CMakeLists.txt, --wrap) and MFMT opens
// the file, "changes" it by an empty write and closes it with its own time.
DWORD __real_get_fattime(void);
static DWORD fattime_set;
DWORD __wrap_get_fattime(void) {
    return fattime_set ? fattime_set : __real_get_fattime();
}

// ---- commands ----
// They run one at a time in the main loop: one path and one FILINFO for all of them (each its own: 2.9 KB more)
static char p[SDG_PATH_MAX + 4];
static FILINFO fi;


typedef void (*cmd_fn)(session_t *s, const char *arg);

static void c_user(session_t *s, const char *arg) {
    (void)arg;
    s->logged = false;
    reply(s, "331 Password, please.");
}

static void c_pass(session_t *s, const char *arg) {
    if (config_password_ok(arg)) {
        s->logged = true;
        s->state = S_IDLE;
        n_logins++;
        config_log("ftp: %s logged in", ipaddr_ntoa(&s->peer));
        reply(s, "230 Logged in, the SD card of the DPI.");
    } else {
        n_bad++;
        config_log("ftp: %s: a wrong password", ipaddr_ntoa(&s->peer));
        reply(s, "530 Wrong password.");
        s->quit = true;
    }
}

static void c_quit(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "221 Goodbye.");
    s->quit = true;
}

static void c_syst(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "215 UNIX Type: L8");
}

static void c_feat(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "211-Features:\r\n PASV\r\n EPSV\r\n SIZE\r\n MDTM\r\n MFMT\r\n MLST type*;size*;modify*;\r\n REST STREAM\r\n"
             " UTF8\r\n211 End");
}

static void c_opts(session_t *s, const char *arg) {
    if (!strncasecmp(arg, "MLST", 4)) reply(s, "200 MLST OPTS type;size;modify;");     // the facts we have, always
    else reply(s, !strncasecmp(arg, "UTF8", 4) ? "200 Names are UTF-8." : "501 Not known.");
}

static void c_noop(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "200 OK.");
}

static void c_help(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "214 DPI FTP: the files of the SD card.");
}

static void c_allo(session_t *s, const char *arg) {
    (void)arg;
    reply(s, "202 Not needed.");
}

static void c_pwd(session_t *s, const char *arg) {
    (void)arg;
    static char q[2 * SDG_PATH_MAX + 4];
    size_t n = 0;
    for (const char *c = s->cwd; *c && n < sizeof(q) - 2; c++) {       // a quote in the name: doubled (RFC 959)
        if (*c == '"') q[n++] = '"';
        q[n++] = *c;
    }
    q[n] = 0;
    reply(s, "257 \"%s\" is the current folder.", q);
}

static void c_cwd(session_t *s, const char *arg) {
    if (!resolve(s, arg, p, sizeof(p)) || (!is_root(p) && (!entry(p, &fi) || !(fi.fattrib & AM_DIR)))) {
        reply(s, "550 No such folder.");
        return;
    }
    snprintf(s->cwd, sizeof(s->cwd), "%s", p + 2);
    reply(s, "250 OK, now in %s.", s->cwd);
}

static void c_cdup(session_t *s, const char *arg) {
    (void)arg;
    c_cwd(s, "..");
}

// TYPE I, L 8: binary. TYPE A (A N) is taken but also binary (as Unicard and vsftpd by default): CP/M texts end
// their lines with CR LF or CR alone, a change would spoil them; the list has CR LF always.
static void c_type(session_t *s, const char *arg) {
    char t = (char)toupper((unsigned char)arg[0]);
    const char *p = arg[0] ? arg + 1 : arg;
    while (*p == ' ') p++;
    if (!arg[0]) {
        reply(s, "501 A type, please.");
        return;
    }
    if ((t == 'I' && !*p) || (t == 'A' && (!*p || (toupper((unsigned char)p[0]) == 'N' && !p[1]))) || (t == 'L' && !strcmp(p, "8"))) {
        reply(s, "200 Binary.");
        return;
    }
    reply(s, t == 'A' || t == 'E' || t == 'I' || t == 'L' ? "504 Not this type." : "501 Not known.");
}

static void c_mode(session_t *s, const char *arg) {
    reply(s, toupper((unsigned char)arg[0]) == 'S' && !arg[1] ? "200 OK." : "504 Only S.");
}

static void c_stru(session_t *s, const char *arg) {
    reply(s, toupper((unsigned char)arg[0]) == 'F' && !arg[1] ? "200 OK." : "504 Only F.");
}

static void c_port(session_t *s, const char *arg) {
    unsigned ip[4], hi, lo;
    if (sscanf(arg, "%u,%u,%u,%u,%u,%u", &ip[0], &ip[1], &ip[2], &ip[3], &hi, &lo) != 6 || ip[0] > 255 || ip[1] > 255 ||
        ip[2] > 255 || ip[3] > 255 || hi > 255 || lo > 255) {
        reply(s, "501 Bad PORT.");
        return;
    }
    ip_addr_t a;
    IP_ADDR4(&a, ip[0], ip[1], ip[2], ip[3]);
    if (!ip_addr_eq(&a, &s->peer)) {
        reply(s, "501 Only to the client itself.");  // FTP bounce
        return;
    }
    data_close(s, true);
    s->port_ip = a;
    s->port_port = (uint16_t)(hi << 8 | lo);
    s->port_set = true;
    reply(s, "200 OK.");
}

static void c_pasv(session_t *s, const char *arg) {
    (void)arg;
    if (!pasv_open(s)) {
        reply(s, "425 No data port free.");
        return;
    }
    const ip4_addr_t *a = ip_2_ip4(&s->local);
    reply(s, "227 Entering Passive Mode (%u,%u,%u,%u,%u,%u).", ip4_addr1(a), ip4_addr2(a), ip4_addr3(a), ip4_addr4(a),
          s->pasv_port >> 8, s->pasv_port & 0xFF);
}

static void c_epsv(session_t *s, const char *arg) {
    if (!strcasecmp(arg, "ALL")) {
        reply(s, "200 EPSV only.");
        return;
    }
    if (arg[0] && strcmp(arg, "1")) {
        reply(s, "522 Only IPv4, use (1).");
        return;
    }
    if (!pasv_open(s)) {
        reply(s, "425 No data port free.");
        return;
    }
    reply(s, "229 Entering Extended Passive Mode (|||%u|).", s->pasv_port);
}

// mode: 0 LIST, 1 NLST, 2 MLSD (the state S_LIST + mode)
static void c_list_common(session_t *s, const char *arg, int mode) {
    while (mode < 2 && *arg == '-') {   // options of ls ("-la") are skipped, the rest is a path
        while (*arg && *arg != ' ') arg++;
        while (*arg == ' ') arg++;
    }
    bool dir = true;
    if (!resolve(s, *arg ? arg : ".", p, sizeof(p))) {
        reply(s, "550 No such folder.");
        return;
    }
    if (!is_root(p)) {
        if (!entry(p, &fi)) {
            reply(s, "550 No such file or folder.");
            return;
        }
        dir = fi.fattrib & AM_DIR;
    }
    if (mode == 2 && !dir) {
        reply(s, "501 Not a folder (MLST tells about a file).");
        return;
    }
    if (!data_open(s)) {
        reply(s, "425 Use PASV, EPSV or PORT first.");
        return;
    }
    if (!xfer_begin(s, PAGES_OUT)) return;
    if (dir) {
        FRESULT fr = f_opendir(&s->x->d, p);
        if (fr) {
            transfer_stop(s, fr_reply(fr));
            return;
        }
        s->dir_open = true;
        snprintf(s->name, sizeof(s->name), "%s", p + 2);
    } else {
        s->single = true;
        s->x->one = fi;
        set_name(s, p);
    }
    s->state = (uint8_t)(S_LIST + mode);
    reply(s, "150 Here comes the list.");
}

static void c_list(session_t *s, const char *arg) {
    c_list_common(s, arg, 0);
}

static void c_nlst(session_t *s, const char *arg) {
    c_list_common(s, arg, 1);
}

static void c_mlsd(session_t *s, const char *arg) {
    c_list_common(s, arg, 2);
}

// MLST: the facts of one file or folder on the control connection
static void c_mlst(session_t *s, const char *arg) {
    static char f[64];
    if (!resolve(s, *arg ? arg : ".", p, sizeof(p))) {
        reply(s, "550 No such file or folder.");
        return;
    }
    if (is_root(p)) {
        strcpy(f, "type=dir;");
    } else if (!entry(p, &fi)) {
        reply(s, "550 No such file or folder.");
        return;
    } else {
        facts(f, sizeof(f), &fi);
    }
    reply(s, "250-Listing %s\r\n %s %s\r\n250 End.", p + 2, f, p + 2);
}

static void c_retr(session_t *s, const char *arg) {
    uint32_t rest = s->rest;
    s->rest = 0;
    if (!resolve(s, arg, p, sizeof(p)) || !entry(p, &fi) || (fi.fattrib & AM_DIR)) {
        reply(s, "550 No such file.");
        return;
    }
    if (rest > fi.fsize) {
        reply(s, "554 REST past the end.");
        return;
    }
    if (!data_open(s)) {
        reply(s, "425 Use PASV, EPSV or PORT first.");
        return;
    }
    if (!xfer_begin(s, PAGES_OUT)) return;
    snprintf(s->x->target, sizeof(s->x->target), "%s", p);
    FRESULT fr = sdg_open_read(&s->x->f, p, &s->x->borrowed);   // an image in use: through its card
    if (fr) {
        transfer_stop(s, fr_reply(fr));
        return;
    }
    s->file_open = true;
    if (sdg_secret_file(&s->x->f)) {
        transfer_stop(s, "550 No such file.");
        return;
    }
    if (rest && f_lseek(&s->x->f, rest) != FR_OK) {
        transfer_stop(s, "554 REST failed.");
        return;
    }
    set_name(s, p);
    s->state = S_RETR;
    if (s->x->borrowed) config_log("ftp: %s sent while an emulated card has it open", p + 2);
    reply(s, "150 Sending %s (%lu bytes%s).", base(p), (unsigned long)(fi.fsize - rest),
          s->x->borrowed ? ", in use by an emulated card: as it is now" : "");
}

// STOR, APPE: a new file goes into a temporary one first; APPE and REST + STOR write in place
static void c_stor_common(session_t *s, const char *arg, bool append) {
    uint32_t rest = s->rest;
    s->rest = 0;
    if (!*arg || !resolve(s, arg, p, sizeof(p)) || is_root(p) || hidden_path(p)) {
        reply(s, "553 Not this name.");
        return;
    }
    bool exists = f_stat(p, &fi) == FR_OK;
    if (exists && (fi.fattrib & (AM_DIR | AM_HID | AM_SYS))) {
        reply(s, "553 A folder or a hidden entry has this name.");
        return;
    }
    if (exists && secret(p)) {
        reply(s, "553 Not this name.");
        return;
    }
    if (rest && (!exists || rest > fi.fsize)) {
        reply(s, "554 REST past the end.");
        return;
    }
    if (!data_open(s)) {
        reply(s, "425 Use PASV, EPSV or PORT first.");
        return;
    }
    if (!xfer_begin(s, PAGES_IN)) return;
    xfer_t *x = s->x;
    snprintf(x->target, sizeof(x->target), "%s", p);
    FRESULT fr;
    if (append || rest) {
        fr = f_open(&x->f, p, FA_WRITE | (append ? FA_OPEN_APPEND : FA_OPEN_ALWAYS));
        if (!fr && rest && (f_lseek(&x->f, rest) != FR_OK || f_truncate(&x->f) != FR_OK)) {
            f_close(&x->f);
            fr = FR_DISK_ERR;
        }
    } else {
        if (exists) {                   // in use by a card: at once, not after the whole transfer
            fr = f_open(&x->f, p, FA_READ | FA_WRITE);
            if (fr) {
                transfer_stop(s, fr_reply(fr));
                return;
            }
            f_close(&x->f);
        }
        snprintf(x->tmp, sizeof(x->tmp), "%.*s/" SDG_FTP_TMP "%d.TMP", (int)(strrchr(p, '/') - p), p, (int)(s - ses));
        fr = f_open(&x->f, x->tmp, FA_WRITE | FA_CREATE_ALWAYS);
        if (fr) x->tmp[0] = 0;
    }
    if (fr) {
        transfer_stop(s, fr_reply(fr));
        return;
    }
    s->file_open = true;
    set_name(s, p);
    s->state = S_STOR;
    reply(s, "150 Send %s.", base(p));
}

static void c_stor(session_t *s, const char *arg) {
    c_stor_common(s, arg, false);
}

static void c_appe(session_t *s, const char *arg) {
    c_stor_common(s, arg, true);
}

static void c_rest(session_t *s, const char *arg) {
    if (!isdigit((unsigned char)*arg)) {
        reply(s, "501 A number, please.");
        return;
    }
    unsigned long n = 0;
    while (isdigit((unsigned char)*arg)) n = n * 10 + (unsigned long)(*arg++ - '0');
    s->rest = (uint32_t)n;
    reply(s, "350 Restarting at %lu.", n);
}

static void c_size(session_t *s, const char *arg) {
    if (!resolve(s, arg, p, sizeof(p)) || !entry(p, &fi) || (fi.fattrib & AM_DIR)) reply(s, "550 No such file.");
    else reply(s, "213 %lu", (unsigned long)fi.fsize);
}

static void c_mdtm(session_t *s, const char *arg) {
    if (!resolve(s, arg, p, sizeof(p)) || !entry(p, &fi)) {
        reply(s, "550 No such file.");
        return;
    }
    char t[16];
    utc_stamp(t, fi.fdate, fi.ftime);
    reply(s, "213 %s", t);
}

// MFMT YYYYMMDDHHMMSS[.sss] path, the time in UTC (draft-somers-ftp-mfxx): Total Commander and FileZilla keep the
// time of a file on upload with it
static void c_mfmt(session_t *s, const char *arg) {
    unsigned v[6];
    int n = 0;
    if (sscanf(arg, "%4u%2u%2u%2u%2u%2u%n", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &n) != 6 || n != 14 ||
        v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 || v[3] > 23 || v[4] > 59 || v[5] > 60) {
        reply(s, "501 MFMT YYYYMMDDHHMMSS path, please.");
        return;
    }
    const char *a = arg + 14;
    if (*a == '.') while (isdigit((unsigned char)*++a)) {}
    if (*a != ' ' || !a[1]) {
        reply(s, "501 MFMT YYYYMMDDHHMMSS path, please.");
        return;
    }
    uint32_t utc = (uint32_t)systime_days_from_civil((int)v[0], (int)v[1], (int)v[2]) * 86400u + v[3] * 3600u +
                   v[4] * 60u + v[5];
    uint32_t local = utc + (uint32_t)systime_utc_offset(utc), r = local % 86400u;
    int y, m, d;
    systime_civil_from_days((int32_t)(local / 86400u), &y, &m, &d);
    if (y < 1980 || y > 2107) {
        reply(s, "501 A year from 1980 to 2107.");
        return;
    }
    if (!resolve(s, a + 1, p, sizeof(p)) || !entry(p, &fi) || (fi.fattrib & AM_DIR) || secret(p)) {
        reply(s, "550 No such file.");
        return;
    }
    static FIL mf;
    FRESULT fr = f_open(&mf, p, FA_WRITE | FA_OPEN_EXISTING);     // in use by a card: FR_LOCKED, 450
    if (fr) {
        reply(s, "%s", fr_reply(fr));
        return;
    }
    UINT bw = 0;
    fattime_set = (DWORD)(y - 1980) << 25 | (DWORD)m << 21 | (DWORD)d << 16 | (DWORD)(r / 3600u) << 11 |
                  (DWORD)(r / 60u % 60u) << 5 | (DWORD)(r % 60u / 2u);
    fr = f_write(&mf, "", 0, &bw);      // marks the file changed: f_close writes its time
    FRESULT fc = f_close(&mf);
    fattime_set = 0;
    if (fr || fc) {
        reply(s, "%s", fr_reply(fr ? fr : fc));
        return;
    }
    reply(s, "213 Modify=%.14s; %s", arg, p + 2);
}

static void c_dele(session_t *s, const char *arg) {
    if (!resolve(s, arg, p, sizeof(p)) || !entry(p, &fi) || (fi.fattrib & AM_DIR) || secret(p)) {
        reply(s, "550 No such file.");
        return;
    }
    FRESULT fr = f_unlink(p);
    if (fr) {
        reply(s, "%s", fr_reply(fr));
        return;
    }
    config_log("ftp: %s deleted", p + 2);
    reply(s, "250 Deleted.");
}

static void c_rmd(session_t *s, const char *arg) {
    if (!resolve(s, arg, p, sizeof(p)) || !entry(p, &fi) || !(fi.fattrib & AM_DIR)) {
        reply(s, "550 No such folder.");
        return;
    }
    if (is_dpi(p)) {
        reply(s, "550 The folder of the configuration stays.");
        return;
    }
    FRESULT fr = f_unlink(p);
    if (fr) {
        reply(s, "%s", fr_reply(fr));
        return;
    }
    config_log("ftp: folder %s deleted", p + 2);
    reply(s, "250 Deleted.");
}

static void c_mkd(session_t *s, const char *arg) {
    if (!*arg || !resolve(s, arg, p, sizeof(p)) || is_root(p) || hidden_path(p)) {
        reply(s, "550 Not this name.");
        return;
    }
    FRESULT fr = f_mkdir(p);
    if (fr) {
        reply(s, "%s", fr_reply(fr));
        return;
    }
    config_log("ftp: folder %s made", p + 2);
    reply(s, "257 \"%s\" made.", p + 2);
}

static void c_rnfr(session_t *s, const char *arg) {
    s->have_from = false;
    if (!*arg || !resolve(s, arg, s->from, sizeof(s->from)) || !entry(s->from, &fi) || is_dpi(s->from) || secret(s->from)) {
        reply(s, "550 No such file or folder.");
        return;
    }
    if ((fi.fattrib & AM_DIR) && sdg_image_under(s->from)) {
        reply(s, "450 A disk image in this folder is in use by an emulated card: eject it first.");
        return;
    }
    s->have_from = true;
    reply(s, "350 The new name, please.");
}

static void c_rnto(session_t *s, const char *arg) {
    if (!s->have_from) {
        reply(s, "503 RNFR first.");
        return;
    }
    s->have_from = false;
    if (!*arg || !resolve(s, arg, p, sizeof(p)) || is_root(p) || hidden_path(p)) {
        reply(s, "553 Not this name.");
        return;
    }
    size_t l = strlen(s->from);
    if (!strncasecmp(p, s->from, l) && p[l] == '/') {
        reply(s, "553 A folder can not go into itself.");
        return;
    }
    FRESULT fr = f_rename(s->from, p);
    if (fr) {
        reply(s, "%s", fr_reply(fr));
        return;
    }
    config_log("ftp: %s renamed to %s", s->from + 2, p + 2);
    reply(s, "250 Renamed.");
}

static void c_abor(session_t *s, const char *arg) {
    (void)arg;
    if (TRANSFER(s)) transfer_stop(s, "426 Transfer aborted.");
    else data_close(s, true);
    reply(s, "226 Aborted.");
}

typedef struct {
    const char *name;
    cmd_fn fn;
    uint8_t flags;
} ftp_cmd_t;
#define F_OPEN 1                        // before the login too
#define F_BUSY 2                        // during a transfer too
#define F_SD   4                        // needs the SD card

static const ftp_cmd_t cmds[] = {
    {"USER", c_user, F_OPEN}, {"PASS", c_pass, F_OPEN}, {"QUIT", c_quit, F_OPEN | F_BUSY},
    {"SYST", c_syst, F_OPEN | F_BUSY}, {"FEAT", c_feat, F_OPEN | F_BUSY}, {"OPTS", c_opts, F_OPEN | F_BUSY},
    {"NOOP", c_noop, F_OPEN | F_BUSY}, {"HELP", c_help, F_OPEN | F_BUSY}, {"ABOR", c_abor, F_BUSY},
    {"PWD", c_pwd, F_BUSY}, {"XPWD", c_pwd, F_BUSY}, {"CWD", c_cwd, F_SD}, {"XCWD", c_cwd, F_SD},
    {"CDUP", c_cdup, F_SD}, {"XCUP", c_cdup, F_SD}, {"TYPE", c_type, 0}, {"MODE", c_mode, 0}, {"STRU", c_stru, 0},
    {"ALLO", c_allo, F_BUSY}, {"PORT", c_port, 0}, {"PASV", c_pasv, 0}, {"EPSV", c_epsv, 0},
    {"LIST", c_list, F_SD}, {"NLST", c_nlst, F_SD}, {"RETR", c_retr, F_SD}, {"STOR", c_stor, F_SD},
    {"APPE", c_appe, F_SD}, {"REST", c_rest, 0}, {"SIZE", c_size, F_SD | F_BUSY}, {"MDTM", c_mdtm, F_SD | F_BUSY},
    {"DELE", c_dele, F_SD}, {"RMD", c_rmd, F_SD}, {"XRMD", c_rmd, F_SD}, {"MKD", c_mkd, F_SD}, {"XMKD", c_mkd, F_SD},
    {"RNFR", c_rnfr, F_SD}, {"RNTO", c_rnto, F_SD}, {"MLSD", c_mlsd, F_SD}, {"MLST", c_mlst, F_SD | F_BUSY},
    {"MFMT", c_mfmt, F_SD},
};

static void command(session_t *s, char *line) {
    char name[5];
    int n = 0;
    while (*line && !isalpha((unsigned char)*line)) line++;
    if (!*line) return;
    while (isalpha((unsigned char)*line) && n < 4) name[n++] = (char)toupper((unsigned char)*line++);
    name[n] = 0;
    if (isalpha((unsigned char)*line)) {
        reply(s, "500 Unknown command.");
        return;
    }
    const char *arg = *line == ' ' ? line + 1 : line;
    const ftp_cmd_t *c = NULL;
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]) && !c; i++) {
        if (!strcmp(cmds[i].name, name)) c = &cmds[i];
    }
    if (!c) {
        reply(s, "502 Not implemented.");
        return;
    }
    if (!s->logged && !(c->flags & F_OPEN)) {
        reply(s, "530 Log in first.");
        return;
    }
    if (TRANSFER(s) && !(c->flags & F_BUSY)) {
        reply(s, "503 A transfer is running.");
        return;
    }
    if ((c->flags & F_SD) && usb_disk_state() == USB_DISK_PC) {
        reply(s, "450 The SD card is lent to the PC.");
        return;
    }
    if (strcmp(name, "RNTO") && strcmp(name, "RNFR")) s->have_from = false;
    if (strcmp(name, "RETR") && strcmp(name, "STOR") && strcmp(name, "APPE") && strcmp(name, "REST")) s->rest = 0;
    c->fn(s, arg);
}

// the bytes of the control connection: Telnet IAC away, lines by LF (a CR before it away), too long: 500
static void input(session_t *s) {
    if (s->pend) {                      // what did not fit into the ring before
        lock();
        take_input(s);
        unlock();
    }
    while (s->in_r != s->in_w && !s->closed && !s->quit) {
        uint8_t c = (uint8_t)s->in[s->in_r & (IN_RING - 1)];
        s->in_r++;
        if (s->iac == 1) {
            s->iac = 0;
            if (c != 0xFF) {
                if (c >= 0xFB && c <= 0xFE) s->iac = 2;     // WILL, WONT, DO, DONT: one more byte
                continue;
            }
        } else if (s->iac == 2) {
            s->iac = 0;
            continue;
        } else if (c == 0xFF) {
            s->iac = 1;
            continue;
        }
        if (c == '\n') {
            if (s->linelen && s->line[s->linelen - 1] == '\r') s->linelen--;
            s->line[s->linelen] = 0;
            s->last_ms = now_ms();
            if (s->overflow) reply(s, "500 The line is too long.");
            else command(s, s->line);
            s->linelen = 0;
            s->overflow = false;
        } else if (c) {
            if (s->linelen < LINE - 1) s->line[s->linelen++] = (char)c;
            else s->overflow = true;
        }
    }
}

// ---- transfers, one step ----

static void push(session_t *s) {        // [queued, filled) into TCP without a copy, full segments but at the end
    xfer_t *x = s->x;
    lock();
    struct tcp_pcb *pcb = s->data;
    if (pcb) {
        for (int i = 0; i < 4 && s->queued < s->filled; i++) {
            uint32_t at = s->queued % x->size, n = s->filled - s->queued;
            bool to_end = n >= x->size - at;                // the piece up to the end of the ring goes as it is
            if (to_end) n = x->size - at;                   // (2026-11-18: rounded down to whole segments it
            else if (!s->eof) n -= n % TCP_MSS;             // stayed there and RETR stopped after 5840 B)
            uint32_t room = tcp_sndbuf(pcb);
            if (n > room) n = room;
            if (n > 2u * TCP_MSS) n = 2u * TCP_MSS;
            if (!n || tcp_sndqueuelen(pcb) >= TCP_SND_QUEUELEN - 4 || tcp_write(pcb, x->buf + at, (u16_t)n, 0) != ERR_OK) break;
            s->queued += n;
        }
        tcp_output(pcb);
    }
    unlock();
}

static int year_now(void) {
    uint32_t sec, us;
    int y, m, d;
    systime_local(&sec, &us);
    systime_civil_from_days((int32_t)(sec / 86400u), &y, &m, &d);
    return y;
}

// mode: 0 LIST (ls -l, local time), 1 NLST (names), 2 MLSD (facts, UTC)
static int list_line(char *out, size_t size, const FILINFO *fi, int mode, int year) {
    static const char *const mon[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (mode == 1) return snprintf(out, size, "%s\r\n", fi->fname);
    if (mode == 2) {
        int n = facts(out, size, fi);
        return n + snprintf(out + n, size - (size_t)n, " %s\r\n", fi->fname);
    }
    int m = fi->fdate >> 5 & 15, y = 1980 + (fi->fdate >> 9);
    if (m < 1 || m > 12) m = 1;
    char d = (fi->fattrib & AM_DIR) ? 'd' : '-';
    if (y == year) {
        return snprintf(out, size, "%crw-rw-rw-   1 dpi      dpi  %11lu %s %02d %02d:%02d %s\r\n", d, (unsigned long)fi->fsize,
                        mon[m - 1], fi->fdate & 31, fi->ftime >> 11, fi->ftime >> 5 & 63, fi->fname);
    }
    return snprintf(out, size, "%crw-rw-rw-   1 dpi      dpi  %11lu %s %02d %5d %s\r\n", d, (unsigned long)fi->fsize,
                    mon[m - 1], fi->fdate & 31, y, fi->fname);
}

static void ring_put(session_t *s, const void *p, uint32_t n) {     // into the ring at filled (it has the room)
    xfer_t *x = s->x;
    uint32_t at = s->filled % x->size, first = x->size - at < n ? x->size - at : n;
    memcpy(x->buf + at, p, first);
    memcpy(x->buf, (const uint8_t *)p + first, n - first);
    s->filled += n;
}

static void finish(session_t *s, const char *msg) {         // a transfer done: closed gently, answered
    data_close(s, false);
    xfer_end(s);
    s->state = S_IDLE;
    reply(s, "%s", msg);
}

static void step_out(session_t *s, uint32_t now) {          // RETR, LIST, NLST
    xfer_t *x = s->x;
    uint32_t acked = s->acked;
    if (acked != s->bytes) {
        s->bytes = acked;
        s->last_ms = now;
    }
    push(s);
    uint32_t room = x->size - (s->filled - acked);
    if (!s->eof && room >= (s->state == S_RETR ? STEP : (uint32_t)LIST_LINE)) {
        if (s->state == S_RETR) {
            if (x->borrowed && !sdg_still_open(x->target)) {        // ejected meanwhile: its FIL is not the card's
                transfer_stop(s, "426 The image was ejected meanwhile.");
                return;
            }
            uint32_t at = s->filled % x->size, n = STEP;
            if (n > x->size - at) n = x->size - at;
            UINT br = 0;
            if (f_read(&x->f, x->buf + at, n, &br) != FR_OK) {
                transfer_stop(s, "451 The SD card failed.");
                return;
            }
            s->filled += br;
            if (br < n || f_eof(&x->f)) s->eof = true;
        } else {
            static char line[LIST_LINE + 1];
            int year = year_now();
            for (int i = 0; i < LIST_STEP && x->size - (s->filled - acked) >= (uint32_t)LIST_LINE; i++) {
                if (s->single) {
                    s->single = false;
                    ring_put(s, line, (uint32_t)list_line(line, sizeof(line), &x->one, s->state - S_LIST, year));
                    s->eof = true;
                    break;
                }
                if (f_readdir(&x->d, &fi) != FR_OK || !fi.fname[0]) {
                    s->eof = true;
                    break;
                }
                const char *dir = s->name[0] ? s->name : "/";
                if (fi.fattrib & (AM_HID | AM_SYS) || sdg_hidden(dir, fi.fname)) continue;
                ring_put(s, line, (uint32_t)list_line(line, sizeof(line), &fi, s->state - S_LIST, year));
            }
        }
        push(s);
    }
    if (s->eof && acked == s->filled && s->queued == s->filled) {     // all of it acknowledged: the ring is free
        if (s->state == S_RETR) {
            n_sent++;
            bytes_sent += s->filled;
        }
        finish(s, "226 Done.");
    }
}

static void step_in(session_t *s, uint32_t now) {           // STOR, APPE
    xfer_t *x = s->x;
    uint32_t have = s->rx_w - s->rx_r;
    bool fin = s->data_fin;
    uint32_t at = s->rx_r % x->size, n = have;
    if (n > x->size - at) n = x->size - at;
    if (n > STEP) n = STEP;
    if (!fin) n &= ~511u;               // whole sectors while more come: FatFs writes them directly
    if (n) {
        UINT bw = 0;
        FRESULT fr = f_write(&x->f, x->buf + at, n, &bw);
        if (fr || bw < n) {
            transfer_stop(s, fr ? "451 The SD card failed." : "452 The SD card is full.");
            return;
        }
        s->rx_r += n;
        s->bytes += n;
        s->last_ms = now;
        lock();
        if (s->data) tcp_recved(s->data, (u16_t)n);         // only now: the client sends more
        unlock();
        return;
    }
    if (!fin || have) return;
    FRESULT fr = f_close(&x->f);        // all of it came and is on the card
    s->file_open = false;
    if (!fr && x->tmp[0]) {
        fr = f_unlink(x->target);
        if (fr == FR_NO_FILE) fr = FR_OK;
        if (!fr) fr = f_rename(x->tmp, x->target);
        if (!fr) x->tmp[0] = 0;
    }
    if (fr) {
        transfer_stop(s, fr_reply(fr));
        return;
    }
    uint32_t ms = now - s->t0;
    n_got++;
    bytes_got += s->bytes;
    config_log("ftp: %s stored, %lu B in %lu.%01lu s (%s)", x->target + 2, (unsigned long)s->bytes,
               (unsigned long)(ms / 1000u), (unsigned long)(ms % 1000u / 100u), ipaddr_ntoa(&s->peer));
    finish(s, "226 Stored.");
}

static void step(session_t *s, uint32_t now) {
    if (s->data_err) {
        transfer_stop(s, s->data_up ? "426 The data connection broke." : "425 No data connection.");
        return;
    }
    if (!s->data_up) {
        if (older(now, s->last_ms, STALL_MS)) transfer_stop(s, "425 The data connection did not come.");
        return;
    }
    if (usb_disk_state() == USB_DISK_PC) {
        transfer_stop(s, "426 The SD card went to the PC.");
        return;
    }
    if (s->state == S_STOR) step_in(s, now);
    else step_out(s, now);
    if (TRANSFER(s) && older(now, s->last_ms, STALL_MS)) transfer_stop(s, "426 The transfer stalled.");
}

// ---- the session ----

// hard: abort (RST), the client does not take what we have for it
static void session_end(session_t *s, bool hard) {
    if (s->x || s->data || s->listen) transfer_stop(s, NULL);
    lock();
    if (s->pend) {
        pbuf_free(s->pend);
        s->pend = NULL;
    }
    struct tcp_pcb *pcb = s->pcb;
    if (pcb) {
        tcp_arg(pcb, NULL);
        tcp_recv(pcb, NULL);
        tcp_err(pcb, NULL);
        if (hard || tcp_close(pcb) != ERR_OK) tcp_abort(pcb);
        s->pcb = NULL;
    }
    s->state = S_FREE;                  // last: ctl_accept may take it now
    unlock();
}

void ftpd_poll(void) {
    uint32_t now = now_ms();
    for (int i = 0; i < FTPD_SESSIONS; i++) {
        session_t *s = &ses[i];
        if (s->state == S_FREE) continue;
        if (s->greet) {
            s->greet = false;
            reply(s, "220 DPI FTP server: the SD card of the DPI.");
        }
        if (s->closed) {
            session_end(s, false);
            continue;
        }
        uint32_t t0 = time_us_32();
        input(s);
        uint32_t t1 = time_us_32();
        if (t1 - t0 > cmd_us_max) cmd_us_max = t1 - t0;
        if (TRANSFER(s)) {
            step(s, now);
            uint32_t t2 = time_us_32();
            if (t2 - t1 > step_us_max) step_us_max = t2 - t1;
        } else if (older(now, s->last_ms, IDLE_MS) && !s->quit) {
            reply(s, "421 Idle for 10 minutes, closing.");
            s->quit = true;
        }
        flush(s);
        if (s->quit && s->out_n) {      // the client does not take its last answers (Unicard mk3b c118a7b): 10 s
            if (!s->quit_ms) s->quit_ms = now ? now : 1u;
            else if (older(now, s->quit_ms, QUIT_MS)) {
                config_log("ftp: %s did not take its answers after QUIT, connection aborted", ipaddr_ntoa(&s->peer));
                session_end(s, true);
                continue;
            }
        }
        if (s->closed || (s->quit && !s->out_n)) session_end(s, false);
    }
}

void ftpd_sd_leaving(void) {
    for (int i = 0; i < FTPD_SESSIONS; i++) {
        if (ses[i].state != S_FREE && TRANSFER(&ses[i])) transfer_stop(&ses[i], "426 The SD card went to the PC.");
    }
}

void ftpd_init(void) {
    char v[16];
    uint32_t n = 21;
    if (config_get("ftp", "port", v, sizeof(v)) && v[0] && !config_num(v, 65535, &n)) {
        config_problem("DPI.INI [ftp] port=%s: a port or 0, 21 kept", v);
        n = 21;
    }
    port = (uint16_t)n;
    if (!port || !config_tcp_port(port, "FTP ([ftp] port)")) {
        port = 0;
        return;
    }
    lock();
    struct tcp_pcb *p = tcp_new();
    struct tcp_pcb *l = p && tcp_bind(p, IP_ADDR_ANY, port) == ERR_OK ? tcp_listen_with_backlog(p, FTPD_SESSIONS) : NULL;
    if (l) {
        listen_pcb = l;
        tcp_accept(l, ctl_accept);
    } else if (p) {
        tcp_close(p);
    }
    unlock();
    if (!l) {
        config_problem("FTP: port %u could not be opened", port);
        port = 0;
    }
}

uint16_t ftpd_port(void) {
    return port;
}

void ftpd_print(void) {
    static const char *const names[] = {"free", "login", "idle", "LIST", "NLST", "MLSD", "RETR", "STOR"};
    sh_head("FTP", "%s", port ? "on" : "off ([ftp] port=0)");
    if (!port) return;
    sh_line("port", "%u, passive data %u-%u, the password of the web", port, PASV_FIRST, PASV_FIRST + PASV_PORTS - 1);
    uint32_t now = now_ms();
    for (int i = 0; i < FTPD_SESSIONS; i++) {
        session_t *s = &ses[i];
        if (s->state == S_FREE) continue;
        char who[16];
        snprintf(who, sizeof(who), "session %d", i + 1);
        if (TRANSFER(s)) {
            sh_line(who, "%s, %s %s: %lu B, %lu s", ipaddr_ntoa(&s->peer), names[s->state], s->name,
                    (unsigned long)(s->state == S_STOR ? s->rx_r : s->acked), (unsigned long)((now - s->t0) / 1000u));
        } else {
            sh_line(who, "%s, %s, in %s, idle %lu s", ipaddr_ntoa(&s->peer), s->logged ? "logged in" : "not logged in",
                    s->cwd, (unsigned long)((now - s->last_ms) / 1000u));
        }
    }
    sh_line("since start", "%lu logins (%lu wrong), %lu files sent (%llu KB), %lu stored (%llu KB), %lu turned away",
            (unsigned long)n_logins, (unsigned long)n_bad, (unsigned long)n_sent, (unsigned long long)(bytes_sent / 1024u),
            (unsigned long)n_got, (unsigned long long)(bytes_got / 1024u), (unsigned long)n_busy);
    sh_line("main loop", "a step of a transfer at most %lu us, commands at most %lu us (the emulated cards wait meanwhile)",
            (unsigned long)step_us_max, (unsigned long)cmd_us_max);
}
