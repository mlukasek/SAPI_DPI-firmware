// MCP server of the DPI (2026-10-20, docs/funkce/mcp.md): POST /mcp, JSON-RPC 2.0 over "streamable HTTP" with JSON
// answers only (no SSE stream, no session). The tools wrap the console (shell_capture, as POST /api/v1/cmd does)
// and a few helpers of web_api.c, so the DPI says the same as on the console; nothing on the heap, the request is
// read where web.c has it and the answer is built in the buffer of the web (WEB_RESP_MAX).
//   claude mcp add --transport http dpi http://dpi1.local/mcp --header "Authorization: Bearer <[web] password>"
// Protected like /api: the password of [web] (Bearer or X-Password) and Content-Type: application/json (a page of
// another site can not send that without asking first, so it can not reach the DPI through a browser).
// Every tool says whether it only reads (readOnlyHint); Claude Code asks before one that changes something.

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "mcp.h"
#include "web_api.h"
#include "shell.h"
#include "config.h"
#include "repo.h"
#include "koi8.h"
#include "bm.h"
#include "term.h"
#include "repo_fs.h"
#include "ini.h"
#include "filecopy.h"

static bool enabled = true;

void mcp_init(void) {
    char v[8];
    if (config_get("mcp", "enable", v, sizeof(v)) && v[0]) enabled = v[0] == '1' || !strcasecmp(v, "yes");
}

bool mcp_enabled(void) {
    return enabled;
}

// ---- reading the request: a JSON value is [s, e) in the body ----

typedef struct {
    const char *s, *e;
} jv_t;

static const char *ws(const char *p, const char *e) {
    while (p < e && (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n')) p++;
    return p;
}

// one past the end of the value at p, NULL when broken
static const char *skip(const char *p, const char *e) {
    p = ws(p, e);
    if (p >= e) return NULL;
    if (*p == '"') {
        for (p++; p < e; p++) {
            if (*p == '\\') p++;
            else if (*p == '"') return p + 1;
        }
        return NULL;
    }
    if (*p == '{' || *p == '[') {
        int depth = 0;
        while (p < e) {
            if (*p == '"') {
                p = skip(p, e);
                if (!p) return NULL;
                continue;
            }
            if (*p == '{' || *p == '[') depth++;
            else if ((*p == '}' || *p == ']') && --depth == 0) return p + 1;
            p++;
        }
        return NULL;
    }
    while (p < e && !strchr(",}] \t\r\n", *p)) p++;
    return p;
}

// the member 'key' of the object o
static bool member(jv_t o, const char *key, jv_t *out) {
    const char *p = ws(o.s, o.e);
    if (p >= o.e || *p != '{') return false;
    size_t kl = strlen(key);
    for (p++;;) {
        p = ws(p, o.e);
        if (p >= o.e || *p != '"') return false;
        const char *ke = skip(p, o.e);
        if (!ke) return false;
        const char *ks = p + 1;
        p = ws(ke, o.e);
        if (p >= o.e || *p != ':') return false;
        const char *vs = ws(p + 1, o.e), *ve = skip(vs, o.e);
        if (!ve) return false;
        if ((size_t)(ke - 1 - ks) == kl && !memcmp(ks, key, kl)) {
            out->s = vs;
            out->e = ve;
            return true;
        }
        p = ws(ve, o.e);
        if (p < o.e && *p == ',') p++;
    }
}

// a string, decoded into out (UTF-8); false when v is not a string
static bool str(jv_t v, char *out, size_t size) {
    if (v.s >= v.e || *v.s != '"' || !size) return false;
    size_t n = 0;
    for (const char *p = v.s + 1; p < v.e - 1 && n + 4 < size; p++) {
        char c = *p;
        if (c == '\\' && p + 1 < v.e - 1) {
            c = *++p;
            if (c == 'n') c = '\n';
            else if (c == 't') c = '\t';
            else if (c == 'r') c = '\r';
            else if (c == 'b') c = '\b';
            else if (c == 'f') c = '\f';
            else if (c == 'u') {
                unsigned u = 0;
                for (int i = 0; i < 4 && p + 1 < v.e - 1; i++) {
                    char h = *++p;
                    u = u * 16 + (unsigned)(h <= '9' ? h - '0' : (h | 32) - 'a' + 10);
                }
                if (u < 0x80) {
                    out[n++] = (char)u;
                } else if (u < 0x800) {
                    out[n++] = (char)(0xC0 | u >> 6);
                    out[n++] = (char)(0x80 | (u & 63));
                } else {
                    out[n++] = (char)(0xE0 | u >> 12);
                    out[n++] = (char)(0x80 | (u >> 6 & 63));
                    out[n++] = (char)(0x80 | (u & 63));
                }
                continue;
            }
        }
        out[n++] = c;
    }
    out[n] = 0;
    return true;
}

// arguments of a tool
static bool arg_str(jv_t args, const char *key, char *out, size_t size) {
    jv_t v;
    out[0] = 0;
    return member(args, key, &v) && str(v, out, size) && out[0];
}

static long arg_num(jv_t args, const char *key, long def) {
    jv_t v;
    if (!member(args, key, &v)) return def;
    char t[24];
    if (*v.s == '"') {
        if (!str(v, t, sizeof(t)) || !t[0]) return def;
        return strtol(t, NULL, 0);
    }
    size_t n = (size_t)(v.e - v.s) < sizeof(t) - 1 ? (size_t)(v.e - v.s) : sizeof(t) - 1;
    memcpy(t, v.s, n);
    t[n] = 0;
    return strtol(t, NULL, 0);
}

static bool arg_bool(jv_t args, const char *key) {
    jv_t v;
    return member(args, key, &v) && v.e - v.s == 4 && !memcmp(v.s, "true", 4);
}

// a hex value ("F800", "0F800h", "0xF800") into dec-free form for the console: only the hex digits
static bool arg_hex(jv_t args, const char *key, char *out, size_t size) {
    char t[24];
    if (!arg_str(args, key, t, sizeof(t))) {
        long n = arg_num(args, key, -1);
        if (n < 0) return false;
        snprintf(out, size, "%lX", (unsigned long)n);
        return true;
    }
    char *p = t;
    if (p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
    size_t n = strspn(p, "0123456789abcdefABCDEF");
    if (!n || (p[n] && strcasecmp(p + n, "h"))) return false;
    snprintf(out, size, "%.*s", (int)n, p);
    return true;
}

// ---- the answer ----

typedef struct {
    char *b;
    size_t n, size;
} ob_t;

static void put(ob_t *o, const char *s) {
    size_t l = strlen(s);
    if (o->n + l >= o->size) l = o->size - 1 - o->n;
    memcpy(o->b + o->n, s, l);
    o->n += l;
    o->b[o->n] = 0;
}

static void putf(ob_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(ob_t *o, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(o->b + o->n, o->size - o->n, fmt, ap);
    va_end(ap);
    if (r > 0) o->n += (size_t)r < o->size - o->n ? (size_t)r : o->size - 1 - o->n;
}

// the length of one UTF-8 character at p (n bytes left), 0 when it is not valid
static int utf8_len(const unsigned char *p, size_t n) {
    int l = p[0] < 0x80 ? 1 : (p[0] & 0xE0) == 0xC0 ? 2 : (p[0] & 0xF0) == 0xE0 ? 3 : (p[0] & 0xF8) == 0xF0 ? 4 : 0;
    if (!l || (size_t)l > n) return 0;
    for (int i = 1; i < l; i++) {
        if ((p[i] & 0xC0) != 0x80) return 0;
    }
    return l;
}

static size_t esc_len(unsigned char c) {
    if (c == '"' || c == '\\' || c == '\n' || c == '\r' || c == '\t') return 2;
    return c < 0x20 ? 6 : 1;
}

// The text at o->b + o->n (len bytes, put there by the tool) becomes a JSON string in place: bytes that are not
// UTF-8 become '?', then the escapes are filled in from the end backwards (the text only grows). What does not fit
// before the tail (reserved for the end of the answer) is cut, with a note.
static void text_in_place(ob_t *o, size_t len, size_t tail) {
    unsigned char *t = (unsigned char *)o->b + o->n;
    for (size_t i = 0; i < len;) {
        int l = utf8_len(t + i, len - i);
        if (!l) {
            t[i++] = '?';
        } else {
            i += (size_t)l;
        }
    }
    static const char cut[] = "\n[... cut: the answer is limited to 16 KB]";
    size_t room = o->size - o->n - tail - 2, out = 0, keep = 0;
    while (keep < len && out + esc_len(t[keep]) <= room - (sizeof(cut) + 4)) out += esc_len(t[keep++]);
    bool was_cut = keep < len;
    if (was_cut) {                          // whole UTF-8 characters only
        while (keep && (t[keep] & 0xC0) == 0x80) out -= esc_len(t[--keep]);
    }
    unsigned char *w = t + 1 + out;         // after the opening quote
    for (size_t i = keep; i-- > 0;) {
        unsigned char c = t[i];
        if (esc_len(c) == 1) {
            *--w = c;
        } else if (esc_len(c) == 2) {
            *--w = c == '\n' ? 'n' : c == '\r' ? 'r' : c == '\t' ? 't' : (char)c;
            *--w = '\\';
        } else {
            static const char hx[] = "0123456789abcdef";
            w -= 6;
            memcpy(w, "\\u00", 4);
            w[4] = hx[c >> 4];
            w[5] = hx[c & 15];
        }
    }
    t[0] = '"';
    o->n += 1 + out;
    if (was_cut) {
        put(o, "\\n[... cut: the answer is limited to 16 KB]");
    }
    put(o, "\"");
}

// ---- the tools ----

enum { RO = 1, DESTRUCTIVE = 2 };

typedef struct {
    const char *name, *desc, *schema;
    uint8_t flags;
} tool_t;

#define NO_ARGS "{\"type\":\"object\",\"properties\":{}}"

static const tool_t tools[] = {
    {"show", "Show one part of the state of the DPI and SAPI, as the console command of that name prints it: status "
             "(overview), cards (emulated cards and their state), ports (port map of SAPI), bench (physical cards in "
             "the rack), disk (disk images and drives), tape, ramdisk (RAM disk, cache, waits), time, wifi, net, sd "
             "(SD card, errors), config (DPI.INI in use), usb, sapi, dpi (firmware, memory, stacks), lines (serial "
             "lines), mem (RAM pool and heap).",
     "{\"type\":\"object\",\"properties\":{\"what\":{\"type\":\"string\",\"enum\":[\"status\",\"cards\",\"ports\","
     "\"bench\",\"disk\",\"tape\",\"ramdisk\",\"time\",\"wifi\",\"net\",\"sd\",\"config\",\"usb\",\"sapi\",\"dpi\","
     "\"lines\",\"mem\"]},\"detail\":{\"type\":\"boolean\",\"description\":\"more lines (expert mode)\"}},"
     "\"required\":[\"what\"]}",
     RO},
    {"bench_check", "Check by bus master reads (no side effects) that the physical cards listed in DPI.INI [bench] "
                    "answer in the rack of SAPI.",
     NO_ARGS, RO},
    {"log", "The end of /DPI/LOG.TXT: starts, configuration problems, SD card errors, what the web changed.",
     "{\"type\":\"object\",\"properties\":{\"lines\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":300,"
     "\"default\":60}}}",
     RO},
    {"ini", "/DPI/DPI.INI as it is on the SD card (it takes effect after a restart of the DPI).", NO_ARGS, RO},
    {"files", "A folder of the SD card as JSON: n = name, s = size, d = 1 for a folder, t = time, u = 1 in use by an "
              "emulated card.",
     "{\"type\":\"object\",\"properties\":{\"dir\":{\"type\":\"string\",\"default\":\"/\"}}}", RO},
    {"read_file", "A text file of the SD card (UTF-8; other bytes become ?), up to 12 KB from offset 'from' "
                  "(negative: from the end). hex=true: a hex dump of up to 2 KB instead.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"from\":{\"type\":\"integer\"},"
     "\"hex\":{\"type\":\"boolean\"}},\"required\":[\"path\"]}",
     RO},
#if defined(DPI_BOARD_DPI1)
    {"screen", "The text on the AND-1V display (F800h-FFFFh, 64 columns, KOI-8cs2), read by bus master: the Z80 "
               "stops for about 150 us per row. Only while MAP1 is low (CP/M), not while a CGA-1V program maps C000h.",
     "{\"type\":\"object\",\"properties\":{\"rows\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":32,"
     "\"default\":20}}}",
     RO},
    {"peek", "Memory of SAPI by bus master, as hex (up to 256 bytes).",
     "{\"type\":\"object\",\"properties\":{\"addr\":{\"type\":\"string\",\"description\":\"hex, e.g. F800\"},"
     "\"length\":{\"type\":\"integer\",\"minimum\":1,\"maximum\":256,\"default\":64}},\"required\":[\"addr\"]}",
     RO},
    {"poke", "Write bytes into the memory of SAPI by bus master and read them back.",
     "{\"type\":\"object\",\"properties\":{\"addr\":{\"type\":\"string\",\"description\":\"hex\"},\"bytes\":{"
     "\"type\":\"string\",\"description\":\"hex bytes separated by spaces, e.g. 3E 48 D3 B1\"}},"
     "\"required\":[\"addr\",\"bytes\"]}",
     DESTRUCTIVE},
    {"load", "Load a file of the SD card into the memory of SAPI (Intel HEX with its addresses, else binary from addr, "
             "default 0100h).",
     "{\"type\":\"object\",\"properties\":{\"file\":{\"type\":\"string\"},\"addr\":{\"type\":\"string\"}},"
     "\"required\":[\"file\"]}",
     DESTRUCTIVE},
    {"go", "Start code in the memory of SAPI at addr by NMI (the Z80 leaves what it was doing).",
     "{\"type\":\"object\",\"properties\":{\"addr\":{\"type\":\"string\"}},\"required\":[\"addr\"]}", DESTRUCTIVE},
    {"run", "Run a CP/M program (.COM) of the SD card in SAPI as if typed at the A> prompt (the CCP must wait for a "
            "command); the arguments go to its command line.",
     "{\"type\":\"object\",\"properties\":{\"file\":{\"type\":\"string\"},\"args\":{\"type\":\"string\"}},"
     "\"required\":[\"file\"]}",
     DESTRUCTIVE},
    {"debug", "The light debugger: stop (the program of SAPI stops by NMI, its registers are shown), regs (show them), "
              "set (a register: AF BC DE HL IX IY AF' BC' DE' HL' A F B C D E H L I PC SP, value hex), go (it goes on), "
              "step (one instruction), over (a CALL or RST, or a loop that jumps back with a way out, as one), to "
              "(on to the address in value), break (a breakpoint at value; cond: stop only when e.g. A=03, HL>=2000, "
              "(HL)<>FF, (9000)=00 holds; every: only at every n-th such pass), clear (the one at value, or 'all'). "
              "A breakpoint is RST 30h: RAM only, 0030h-0037h is the debugger's while any is set; a reached one shows "
              "in regs; one whose condition does not hold lets the program go on at once (each pass costs ~10 ms). "
              "While stopped, peek and the web show the memory of the program; page 0 at 0066h-00D1h is borrowed.",
     "{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"stop\",\"regs\","
     "\"set\",\"go\",\"step\",\"over\",\"to\",\"break\",\"clear\"]},\"reg\":{\"type\":\"string\"},"
     "\"value\":{\"type\":\"string\",\"description\":\"hex (clear: also all)\"},"
     "\"cond\":{\"type\":\"string\",\"description\":\"break: e.g. A=03, HL>=2000, (HL)<>FF\"},"
     "\"every\":{\"type\":\"integer\",\"description\":\"break: stop at every n-th pass\"}},"
     "\"required\":[\"action\"]}",
     DESTRUCTIVE},
#endif
    {"port_in", "One read of an I/O port of SAPI by bus master (a read may change a card: a UART loses its byte).",
     "{\"type\":\"object\",\"properties\":{\"port\":{\"type\":\"string\",\"description\":\"hex\"}},"
     "\"required\":[\"port\"]}",
     0},
    {"reset_sapi", "Reset SAPI through /RTL (the program running there stops, ECMON starts again).", NO_ARGS,
     DESTRUCTIVE},
    {"card", "Emulated cards in DPI.INI: list (all types the DPI can emulate), on, off (keeps the keys), add (a new "
             "card, free ports found or base given), remove (the section goes, DPI.BAK keeps the file). Changes take "
             "effect after dpi_restart.",
     "{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"list\",\"on\",\"off\",\"add\","
     "\"remove\"]},\"card\":{\"type\":\"string\",\"description\":\"a card (DSM-1, 'dsm', 'DSM-1 #2') or for add a "
     "type\"},\"base\":{\"type\":\"string\",\"description\":\"hex, add only\"}},\"required\":[\"action\"]}",
     DESTRUCTIVE},
    {"delete_file", "Delete a file or an empty folder of the SD card (not one an emulated card has open).",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}", DESTRUCTIVE},
    {"write_file", "Write a file of the SD card: text (UTF-8 as given) or base64 (any bytes). A request holds about "
                   "1.4 KB of data: a longer file goes in pieces, the first without append (a file there is replaced, "
                   "through a temporary file), the next ones with append=true. Never SECRET.INI, not an image an "
                   "emulated card has open.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"},\"text\":{\"type\":\"string\"},"
     "\"base64\":{\"type\":\"string\"},\"append\":{\"type\":\"boolean\"}},\"required\":[\"path\"]}",
     DESTRUCTIVE},
    {"ini_set", "Set a key of /DPI/DPI.INI, an empty value deletes it (values of up to 63 characters). The comments "
                "stay, the file before goes to /DPI/DPI.BAK. It takes effect after dpi_restart.",
     "{\"type\":\"object\",\"properties\":{\"section\":{\"type\":\"string\",\"description\":\"e.g. web or "
     "card.dpp\"},\"key\":{\"type\":\"string\"},\"value\":{\"type\":\"string\"}},\"required\":[\"section\","
     "\"key\",\"value\"]}",
     DESTRUCTIVE},
    {"move", "Move or rename a file or a folder of the SD card (not into itself, not a folder with an image an "
             "emulated card has open, not /DPI).",
     "{\"type\":\"object\",\"properties\":{\"from\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"}},"
     "\"required\":[\"from\",\"to\"]}",
     DESTRUCTIVE},
    {"mkdir", "Make a folder of the SD card.",
     "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\"}},\"required\":[\"path\"]}", 0},
    {"copy", "Copy a file or a folder on the SD card in the background, each file read back and checked by CRC32: "
             "start (from, to; overwrite replaces a file there), status (how far it is), stop (the file being copied "
             "goes). One copy at a time; an image an emulated card has open is copied as it is now.",
     "{\"type\":\"object\",\"properties\":{\"action\":{\"type\":\"string\",\"enum\":[\"start\",\"status\","
     "\"stop\"]},\"from\":{\"type\":\"string\"},\"to\":{\"type\":\"string\"},\"overwrite\":{\"type\":"
     "\"boolean\"}},\"required\":[\"action\"]}",
     DESTRUCTIVE},
    {"dpi_restart", "Restart the DPI in 1 s (SAPI keeps running, the emulated cards come back as SAPI left them). "
                    "cold=true: as at power on, SAPI waits for the cards and is reset.",
     "{\"type\":\"object\",\"properties\":{\"cold\":{\"type\":\"boolean\"}}}", DESTRUCTIVE},
    {"firmware_update", "A new firmware for the DPI from a .uf2 file on the SD card (put it into /DPI/UPDATE through "
                        "the web or FTP): the DPI checks it is for this board, writes it into the other partition of "
                        "its flash, restarts into it and buys it after 3 s; one that does not start properly is left "
                        "for the old one after 17 s. SAPI runs on (it stops for each piece written, ~40 ms); with "
                        "hold=true, DRAM in the rack ([bus] dram=1) or a mapped memory window / RAM-1V of the DPI-1 it "
                        "stands for the whole update and is reset afterwards. Without file: the state of an update; "
                        "call again until it says done (then the DPI restarts) or error. stop=true stops one that runs.",
     "{\"type\":\"object\",\"properties\":{\"file\":{\"type\":\"string\",\"description\":\"a name in /DPI/UPDATE or "
     "a full path\"},\"hold\":{\"type\":\"boolean\"},\"stop\":{\"type\":\"boolean\"}}}",
     DESTRUCTIVE},
    {"cpm", "Type on the console of CP/M (or of any program of SAPI) and read its answer: the DPI is a terminal on an "
            "emulated serial line (by default the one in use, else the first: DSM-1/DSM-1V line A), beside the telnet "
            "and USB sides. text is typed (Czech letters as UTF-8, control keys as JSON escapes, Ctrl+C is u0003), "
            "enter adds a CR "
            "(default true). The answer is what SAPI sent from the typing on, its echo too, once it shows a CP/M prompt "
            "(A> .. P>), after quiet_ms without output (default 1000), when until appears, or after wait_ms (default "
            "3000, at most 25000). A program that waits for a key (TYPE after 22 lines) needs another call; text empty "
            "and enter false only reads more. Text only, not for XMODEM.",
     "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"enter\":{\"type\":\"boolean\"},"
     "\"line\":{\"type\":\"string\",\"description\":\"a number or a part of the name, as show lines lists them\"},"
     "\"wait_ms\":{\"type\":\"integer\"},\"quiet_ms\":{\"type\":\"integer\"},\"until\":{\"type\":\"string\"}}}",
     DESTRUCTIVE},
    {"console", "Any command line of the DPI console, in expert mode ('help' lists them, 'help <command>' explains "
                "one). Prefer the other tools where one fits.",
     "{\"type\":\"object\",\"properties\":{\"command\":{\"type\":\"string\"}},\"required\":[\"command\"]}",
     DESTRUCTIVE},
};

#define TOOLS (sizeof(tools) / sizeof(tools[0]))

static void tools_list(ob_t *o) {
    put(o, "{\"tools\":[");
    for (size_t i = 0; i < TOOLS; i++) {
        const tool_t *t = &tools[i];
        putf(o, "%s{\"name\":\"%s\",\"description\":\"", i ? "," : "", t->name);
        put(o, t->desc);        // the descriptions have no quotes nor backslashes
        put(o, "\",\"inputSchema\":");
        put(o, t->schema);
        putf(o, ",\"annotations\":{\"readOnlyHint\":%s,\"destructiveHint\":%s,\"openWorldHint\":false}}",
             t->flags & RO ? "true" : "false", t->flags & DESTRUCTIVE ? "true" : "false");
    }
    put(o, "]}");
}

#if defined(DPI_BOARD_DPI1)
// the AND-1V rows as text, a bus master session per row (rule: short sessions, DSM-1V keeps one character)
static size_t screen(char *out, size_t size, int rows, const char **err) {
    uint8_t row[65];
    char u[200];
    size_t n = 0;
    bm_init();
    for (int r = 0; r < rows; r++) {
        *err = bm_begin_retry(2000);
        if (*err) return n;
        for (int c = 0; c < 64; c++) row[c] = bm_mem_read((uint16_t)(0xF800 + r * 64 + c));
        *err = bm_end();
        for (int c = 0; c < 64; c++) {
            if (row[c] < 0x20 || row[c] == 0x7F) row[c] = ' ';
        }
        int len = 64;
        while (len && row[len - 1] == ' ') len--;
        row[len] = 0;
        koi8_to_utf8(row, u, sizeof(u));
        n += (size_t)snprintf(out + n, size - n, "%s\n", u);
        if (n >= size) return size - 1;
    }
    *err = NULL;
    return n;
}
#endif

// a hex dump of up to len bytes of data into out
static size_t hexdump(const uint8_t *d, size_t len, uint32_t at, char *out, size_t size) {
    size_t n = 0;
    for (size_t i = 0; i < len && n + 80 < size; i += 16) {
        n += (size_t)snprintf(out + n, size - n, "%06lX:", (unsigned long)(at + i));
        for (size_t k = i; k < i + 16 && k < len; k++) n += (size_t)snprintf(out + n, size - n, " %02X", d[k]);
        n += (size_t)snprintf(out + n, size - n, "\n");
    }
    return n;
}

// base64 into bytes in place (the bytes are fewer); other characters are skipped
static size_t b64_decode(char *s) {
    size_t n = 0;
    unsigned acc = 0;
    int bits = 0;
    for (const char *p = s; *p; p++) {
        char c = *p;
        int v = c >= 'A' && c <= 'Z'   ? c - 'A'
                : c >= 'a' && c <= 'z' ? c - 'a' + 26
                : c >= '0' && c <= '9' ? c - '0' + 52
                : c == '+' || c == '-' ? 62
                : c == '/' || c == '_' ? 63
                                       : -1;
        if (v < 0) continue;
        acc = (acc << 6 | (unsigned)v) & 0xFFFFFF;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            s[n++] = (char)(acc >> bits & 0xFF);
        }
    }
    return n;
}

// the files and DPI.INI (2026-12-03): write_file, ini_set, move, mkdir, copy; true when it is one of them
static bool file_tool(const char *name, jv_t args, char *out, size_t size, size_t *len, bool *ok) {
    char a[100], b[100];
    const char *err = "";
    jv_t v;
    int st;
    *ok = false;
    if (!strcmp(name, "write_file")) {
        if (!arg_str(args, "path", a, sizeof(a))) goto bad_args;
        size_t n;                       // the data at out first, the answer over them afterwards
        if (member(args, "base64", &v) && str(v, out, size / 2)) n = b64_decode(out);
        else if (member(args, "text", &v) && str(v, out, size / 2)) n = strlen(out);
        else goto bad_args;
        bool append = arg_bool(args, "append");
        st = web_api_write(a, out, n, append, &err);
        if (st) *len = (size_t)snprintf(out, size, "%s: %s", a, err);
        else *len = (size_t)snprintf(out, size, "%s: %lu B %s", a, (unsigned long)n, append ? "added" : "written");
        *ok = !st;
        return true;
    }
    if (!strcmp(name, "ini_set")) {
        char key[24], val[72];
        if (!arg_str(args, "section", a, sizeof(a)) || !arg_str(args, "key", key, sizeof(key))) goto bad_args;
        val[0] = 0;
        if (member(args, "value", &v)) {
            if (*v.s == '"') {
                if (!str(v, val, sizeof(val))) goto bad_args;
            } else {                    // a number or true: as written
                snprintf(val, sizeof(val), "%.*s", (int)(v.e - v.s), v.s);
            }
        }
        ini_copy(CONFIG_PATH, "0:/DPI/DPI.BAK");
        int fr = config_set_later(a, key, val, "MCP");
        char k1[4], v1[4];              // the last key of a section deleted: the empty section goes too
        if (!fr && !val[0] && !ini_nth(CONFIG_PATH, a, 0, k1, sizeof(k1), v1, sizeof(v1))) {
            ini_remove_section(CONFIG_PATH, a);
        }
        if (fr) {
            *len = (size_t)snprintf(out, size, "[%s] %s=%s not written (%s)", a, key, val,
                                    fr == FR_INVALID_NAME ? "a bad section or key, or a value over 63 characters"
                                                          : "the SD card failed");
        } else {
            *len = (size_t)snprintf(out, size, "[%s] %s=%s saved in /DPI/DPI.INI (the file before: /DPI/DPI.BAK); "
                                    "dpi_restart applies it", a, key, val);
        }
        *ok = !fr;
        return true;
    }
    if (!strcmp(name, "move")) {
        if (!arg_str(args, "from", a, sizeof(a)) || !arg_str(args, "to", b, sizeof(b))) goto bad_args;
        st = web_api_rename(a, b, &err);
        *len = (size_t)snprintf(out, size, st ? "%s: %s" : "%s moved to %s", a, st ? err : b);
        *ok = !st;
        return true;
    }
    if (!strcmp(name, "mkdir")) {
        if (!arg_str(args, "path", a, sizeof(a))) goto bad_args;
        st = web_api_mkdir(a, &err);
        *len = (size_t)snprintf(out, size, st ? "%s: %s" : "%s made", a, err);
        *ok = !st;
        return true;
    }
    if (!strcmp(name, "copy")) {
        char act[12];
        if (!arg_str(args, "action", act, sizeof(act))) goto bad_args;
        if (!strcmp(act, "start")) {
            if (!arg_str(args, "from", a, sizeof(a)) || !arg_str(args, "to", b, sizeof(b))) goto bad_args;
            st = web_api_copy(a, b, arg_bool(args, "overwrite"), &err);
            *len = (size_t)snprintf(out, size, st ? "%s: %s" : "copying %s to %s (action status tells how far)", a,
                                    st ? err : b);
            *ok = !st;
            return true;
        }
        if (!strcmp(act, "stop")) filecopy_stop();
        else if (strcmp(act, "status")) goto bad_args;
        static const char *const names[] = {"idle", "copying", "copying", "verifying", "done", "error"};
        filecopy_info_t i;
        filecopy_info(&i);
        int n = snprintf(out, size, "%s: %s -> %s, %lu files, %lu B in %lu.%lu s", i.state < 6 ? names[i.state] : "?",
                         i.from ? i.from : "-", i.to ? i.to : "-", (unsigned long)i.files, (unsigned long)i.bytes,
                         (unsigned long)(i.ms / 1000u), (unsigned long)(i.ms % 1000u / 100u));
        if (i.error) n += snprintf(out + n, size - (size_t)n, ", %s", i.error);
        else if (i.now && i.now[0] && i.state != FILECOPY_DONE) {
            n += snprintf(out + n, size - (size_t)n, ", now %s", i.now);
        }
        *len = (size_t)n;
        *ok = i.state != FILECOPY_ERROR;
        return true;
    }
    return false;
bad_args:
    *len = (size_t)snprintf(out, size, "missing or bad arguments: see the inputSchema of '%s'", name);
    return true;
}

// runs the tool, its text at out; false: the tool failed (isError), the text says why
static bool tool_call(const char *name, jv_t args, char *out, size_t size, size_t *len) {
    char line[200], a[100], b[100];
    const char *err = NULL;
    line[0] = 0;
    *len = 0;
    bool fok;
    if (file_tool(name, args, out, size, len, &fok)) return fok;
    if (!strcmp(name, "show")) {
        if (!arg_str(args, "what", a, sizeof(a)) || !web_api_is_view(a)) {
            *len = (size_t)snprintf(out, size, "unknown 'what'");
            return false;
        }
        *len = shell_capture(a, arg_bool(args, "detail"), false, false, out, size);
        return true;
    }
    if (!strcmp(name, "bench_check")) snprintf(line, sizeof(line), "bench check");
    else if (!strcmp(name, "log") || !strcmp(name, "ini") || !strcmp(name, "read_file")) {
        bool hex = arg_bool(args, "hex"), log = !strcmp(name, "log");
        long from = 0, lines = arg_num(args, "lines", 60);
        if (lines < 1) lines = 1;
        if (lines > 300) lines = 300;
        // the text goes to the second half, the hex dump of it (if wanted) to the first
        size_t half = size / 2, cap = hex ? 2048 : (size - 1 < 12288 ? size - 1 : 12288);
        if (log) {
            snprintf(a, sizeof(a), "/DPI/LOG.TXT");
            from = -(lines * 110 < (long)cap ? lines * 110 : (long)cap);
        } else if (!strcmp(name, "ini")) {
            snprintf(a, sizeof(a), "/DPI/DPI.INI");
        } else {
            if (!arg_str(args, "path", a, sizeof(a))) {
                *len = (size_t)snprintf(out, size, "'path' missing");
                return false;
            }
            from = arg_num(args, "from", 0);
        }
        char *at = hex ? out + half : out;
        uint32_t total;
        size_t got;
        int st = web_api_read(a, (int32_t)from, at, cap + 1, &got, &total, &err);
        if (st) {
            *len = (size_t)snprintf(out, size, "%s: %s", a, err);
            return false;
        }
        if (hex) {
            uint32_t start = from >= 0 ? (uint32_t)from : (uint32_t)(-from) >= total ? 0 : total - (uint32_t)(-from);
            *len = hexdump((const uint8_t *)at, got, start, out, half);
            return true;
        }
        if (log) {                          // whole lines only, the last 'lines' of them
            char *p = at;
            if (total > (uint32_t)(-from)) {    // the first line is only a part of one
                char *nl = memchr(p, '\n', got);
                if (nl) p = nl + 1;
            }
            size_t l = got - (size_t)(p - at);
            int seen = 0;
            size_t k = l;
            while (k > 0) {
                if (p[k - 1] == '\n' && k != l && ++seen >= lines) break;
                k--;
            }
            memmove(out, p + k, l - k);
            *len = l - k;
        } else {
            *len = got;
        }
        return true;
    }
    else if (!strcmp(name, "files")) {
        if (!arg_str(args, "dir", a, sizeof(a))) snprintf(a, sizeof(a), "/");
        int st;
        *len = web_api_files(a, out, size, &st);
        return st == 200;
    }
#if defined(DPI_BOARD_DPI1)
    else if (!strcmp(name, "screen")) {
        long rows = arg_num(args, "rows", 20);
        if (rows < 1) rows = 1;
        if (rows > 32) rows = 32;
        *len = screen(out, size, (int)rows, &err);
        if (err) *len += (size_t)snprintf(out + *len, size - *len, "bus master: %s\n", err);
        return !err;
    } else if (!strcmp(name, "peek")) {
        if (!arg_hex(args, "addr", a, sizeof(a))) goto bad_args;
        snprintf(line, sizeof(line), "bus peek %s %ld", a, arg_num(args, "length", 64));
    } else if (!strcmp(name, "poke")) {
        if (!arg_hex(args, "addr", a, sizeof(a)) || !arg_str(args, "bytes", b, sizeof(b))) goto bad_args;
        snprintf(line, sizeof(line), "bus poke %s %s", a, b);
    } else if (!strcmp(name, "load")) {
        if (!arg_str(args, "file", b, sizeof(b))) goto bad_args;
        if (arg_hex(args, "addr", a, sizeof(a))) snprintf(line, sizeof(line), "bus load %s %s", b, a);
        else snprintf(line, sizeof(line), "bus load %s", b);
    } else if (!strcmp(name, "go")) {
        if (!arg_hex(args, "addr", a, sizeof(a))) goto bad_args;
        snprintf(line, sizeof(line), "bus go %s", a);
    } else if (!strcmp(name, "run")) {
        if (!arg_str(args, "file", b, sizeof(b))) goto bad_args;
        arg_str(args, "args", a, sizeof(a));
        snprintf(line, sizeof(line), "bus run %s %s", b, a);
    } else if (!strcmp(name, "debug")) {
        if (!arg_str(args, "action", a, sizeof(a))) goto bad_args;
        if (!strcmp(a, "regs")) {
            snprintf(line, sizeof(line), "debug");
        } else if (!strcmp(a, "set")) {
            char v[16];
            if (!arg_str(args, "reg", b, sizeof(b)) || !arg_hex(args, "value", v, sizeof(v))) goto bad_args;
            snprintf(line, sizeof(line), "debug set %s %s", b, v);
        } else if (!strcmp(a, "break") || !strcmp(a, "clear") || !strcmp(a, "to")) {
            char v[16], cond[24] = "";
            long every = 0;
            if (!strcmp(a, "clear") && arg_str(args, "value", v, sizeof(v)) && !strcmp(v, "all")) {
                snprintf(line, sizeof(line), "debug clear all");
            } else {
                if (!arg_hex(args, "value", v, sizeof(v))) goto bad_args;
                int n = snprintf(line, sizeof(line), "debug %s %s", a, v);
                if (!strcmp(a, "break") && arg_str(args, "cond", cond, sizeof(cond)) && cond[0] && !strchr(cond, ' ')) {
                    n += snprintf(line + n, sizeof(line) - (size_t)n, " if %s", cond);
                }
                if (!strcmp(a, "break") && (every = arg_num(args, "every", 0)) > 1) {
                    snprintf(line + n, sizeof(line) - (size_t)n, " every %ld", every);
                }
            }
        } else if (!strcmp(a, "stop") || !strcmp(a, "go") || !strcmp(a, "step") || !strcmp(a, "over")) {
            snprintf(line, sizeof(line), "debug %s", a);
        } else {
            goto bad_args;
        }
    }
#endif
    else if (!strcmp(name, "port_in")) {
        if (!arg_hex(args, "port", a, sizeof(a))) goto bad_args;
        snprintf(line, sizeof(line), "bus in %s", a);
    } else if (!strcmp(name, "reset_sapi")) {
        snprintf(line, sizeof(line), "rtl");
    } else if (!strcmp(name, "card")) {
        if (!arg_str(args, "action", a, sizeof(a))) goto bad_args;
        if (!strcmp(a, "list")) {
            snprintf(line, sizeof(line), "card list");
        } else {
            if (!arg_str(args, "card", b, sizeof(b))) goto bad_args;
            char base[16] = "";
            if (!strcmp(a, "add")) arg_hex(args, "base", base, sizeof(base));
            snprintf(line, sizeof(line), "card %s %s %s", a, b, base);
        }
    } else if (!strcmp(name, "delete_file")) {
        if (!arg_str(args, "path", a, sizeof(a))) goto bad_args;
        int st = web_api_delete(a, &err);
        *len = (size_t)snprintf(out, size, st ? "%s: %s" : "%s deleted", a, err);
        return !st;
    } else if (!strcmp(name, "dpi_restart")) {
        snprintf(line, sizeof(line), arg_bool(args, "cold") ? "dpi restart cold" : "dpi restart");
    } else if (!strcmp(name, "firmware_update")) {
        char file[96];
        if (arg_bool(args, "stop")) snprintf(line, sizeof(line), "dpi update stop");
        else if (arg_str(args, "file", file, sizeof(file)) && file[0] && !strchr(file, ' ')) {
            snprintf(line, sizeof(line), "dpi update %s%s", file, arg_bool(args, "hold") ? " hold" : "");
        } else {
            snprintf(line, sizeof(line), "dpi update");
        }
    } else if (!strcmp(name, "console")) {
        if (!arg_str(args, "command", line, sizeof(line))) goto bad_args;
        char *nl = strpbrk(line, "\r\n");                       // one line
        if (nl) *nl = 0;
    }
    if (!line[0]) goto bad_args;
    *len = shell_capture(line, true, false, false, out, size);
    return true;
bad_args:
    *len = (size_t)snprintf(out, size, "missing or bad arguments: see the inputSchema of '%s'", name);
    return false;
}

// ---- JSON-RPC ----

static void rpc_error(ob_t *o, const char *id, int code, const char *msg) {
    putf(o, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"error\":{\"code\":%d,\"message\":\"%s\"}}", id, code, msg);
}

static void answer(web_resp_t *r, int status, ob_t *o) {
    r->status = status;
    r->type = "application/json";
    r->body = o->b;
    r->len = o->n;
}

// ---- the tool cpm: typed now, answered later (web_resp_t later) once SAPI has said its part ----

static struct {
    bool on;
    char id[72];                        // of the JSON-RPC request
    uint32_t from, t0, wait_ms, quiet_ms;
    char until[32];
} cpm;

static const char tail_ok[] = "}],\"isError\":false}}", tail_bad[] = "}],\"isError\":true}}";

static bool cpm_later(web_resp_t *r, char *buf, size_t size) {
    if (!r) {                           // the client went away
        cpm.on = false;
        return true;
    }
    uint32_t el = to_ms_since_boot(get_absolute_time()) - cpm.t0, quiet = serline_tap_quiet_ms();
    bool said = serline_tap_count() > cpm.from;
    const char *why = NULL;
    if (said && quiet >= 150 && term_at_prompt()) why = "a prompt";
    else if (said && quiet >= cpm.quiet_ms) why = "quiet";
    else if (el >= cpm.wait_ms) why = "wait_ms";
    if (cpm.until[0] && said && !why) {         // until: in the last bytes
        uint32_t c = serline_tap_count(), f = c - cpm.from > 96 ? c - 96 : cpm.from;
        char t[200];
        bool lost;
        term_plain(&f, &lost, t, sizeof(t));
        if (strstr(t, cpm.until)) why = "until";
    }
    if (!why) return false;
    ob_t o = {buf, 0, size};
    putf(&o, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":{\"content\":[{\"type\":\"text\",\"text\":", cpm.id);
    size_t cap = size - o.n - sizeof(tail_bad) - 64, n = 0;
    bool lost;
    uint32_t f = cpm.from;
    char *t = buf + o.n;
    size_t body = term_plain(&f, &lost, t + 80, cap - 160);    // room in front for the note on what was lost
    if (lost) n += (size_t)snprintf(t, 80, "[... the start is gone: more than 4 KB came]\n");
    memmove(t + n, t + 80, body);
    n += body;
    n += (size_t)snprintf(t + n, cap - n, "\n[%lu ms, ended by %s]", (unsigned long)el, why);
    text_in_place(&o, n, sizeof(tail_bad));
    put(&o, tail_ok);
    answer(r, 200, &o);
    cpm.on = false;
    return true;
}

// the tool cpm: the keys go to SAPI now; false: refused at once, the text at out says why
static bool cpm_start(jv_t args, const char *id, char *out, size_t size, size_t *len) {
    char w[32], text[200];
    jv_t v;
    if (cpm.on) {
        *len = (size_t)snprintf(out, size, "another cpm call is waiting for SAPI");
        return false;
    }
    arg_str(args, "line", w, sizeof(w));
    serline_t *l = term_line(w);
    const char *err = l ? serline_tap(l) : "no such line (show lines lists them)";
    if (err) {
        *len = (size_t)snprintf(out, size, "%s", err);
        return false;
    }
    arg_str(args, "text", text, sizeof(text) - 1);
    if (!member(args, "enter", &v) || arg_bool(args, "enter")) strcat(text, "\r");
    cpm.from = serline_tap_count();
    size_t n = strlen(text), chars = 0;
    for (size_t i = 0; i < n; i++) chars += ((uint8_t)text[i] & 0xC0) != 0x80;
    if (term_type(text, n) < chars) {
        *len = (size_t)snprintf(out, size, "the keys do not fit: SAPI has not taken the last ones yet");
        return false;
    }
    long wait = arg_num(args, "wait_ms", 3000), quiet = arg_num(args, "quiet_ms", 1000);
    cpm.wait_ms = (uint32_t)(wait < 100 ? 100 : wait > 25000 ? 25000 : wait);
    cpm.quiet_ms = (uint32_t)(quiet < 50 ? 50 : quiet);
    arg_str(args, "until", cpm.until, sizeof(cpm.until));
    snprintf(cpm.id, sizeof(cpm.id), "%s", id);
    cpm.t0 = to_ms_since_boot(get_absolute_time());
    cpm.on = true;
    return true;
}

static const char instructions[] =
    "The DPI (" DPI_BOARD_NAME ") is a card on the bus of a SAPI-1, a Czechoslovak Z80 computer of the 1980s. It "
    "emulates cards of SAPI (disks, RAM disks, serial lines, clocks, floppy controllers) with images on its SD card, "
    "serves the Repository API to programs under CP/M and can take the bus as bus master. The console of the DPI "
    "(tool console, 'help') can do everything; the other tools are its common commands. Changes of DPI.INI take "
    "effect after dpi_restart. Ask the user before tools that reset SAPI or write its memory while a program runs.";

void mcp_handle(const web_req_t *q, web_resp_t *r, char *buf, size_t size) {
    ob_t o = {buf, 0, size};
    buf[0] = 0;
    if (strcmp(q->method, "POST")) {           // no SSE stream (GET), no session to end (DELETE)
        put(&o, "{\"error\":\"POST only\"}");
        answer(r, 405, &o);
        return;
    }
    if (!q->json) {
        put(&o, "{\"error\":\"Content-Type: application/json\"}");
        answer(r, 400, &o);
        return;
    }
    if (!config_password_ok(q->password)) {
        put(&o, "{\"error\":\"password: Authorization: Bearer <[web] password>\"}");
        answer(r, 401, &o);
        return;
    }
    jv_t req = {q->body, q->body + q->body_len}, v;
    req.s = ws(req.s, req.e);
    char id[72] = "null", method[40] = "";
    if (req.s >= req.e || *req.s != '{' || !member(req, "method", &v) || !str(v, method, sizeof(method))) {
        rpc_error(&o, id, -32700, "a JSON-RPC request object expected (no batches)");
        answer(r, 400, &o);
        return;
    }
    bool has_id = member(req, "id", &v);
    if (has_id) snprintf(id, sizeof(id), "%.*s", (int)(v.e - v.s < 64 ? v.e - v.s : 64), v.s);
    if (!has_id) {                              // a notification (notifications/initialized ...): no answer
        r->status = 202;
        r->type = "application/json";
        r->body = buf;
        r->len = 0;
        return;
    }
    jv_t params = {"{}", NULL};
    params.e = params.s + 2;
    member(req, "params", &params);
    putf(&o, "{\"jsonrpc\":\"2.0\",\"id\":%s,\"result\":", id);
    if (!strcmp(method, "initialize")) {
        static const char *const versions[] = {"2025-06-18", "2025-03-26", "2024-11-05"};
        char want[24] = "";
        const char *ver = versions[0];
        if (member(params, "protocolVersion", &v) && str(v, want, sizeof(want))) {
            for (size_t i = 0; i < sizeof(versions) / sizeof(versions[0]); i++) {
                if (!strcmp(want, versions[i])) ver = versions[i];
            }
        }
        putf(&o, "{\"protocolVersion\":\"%s\",\"capabilities\":{\"tools\":{\"listChanged\":false}},"
                 "\"serverInfo\":{\"name\":\"dpi\",\"title\":\"%s for SAPI-1\",\"version\":\"%s\"},"
                 "\"instructions\":\"%s\"}}",
             ver, DPI_BOARD_NAME, DPI_VERSION_TEXT, instructions);
    } else if (!strcmp(method, "ping")) {
        put(&o, "{}}");
    } else if (!strcmp(method, "tools/list")) {
        tools_list(&o);
        put(&o, "}");
    } else if (!strcmp(method, "tools/call")) {
        char name[32];
        jv_t args = {"{}", NULL};
        args.e = args.s + 2;
        if (!member(params, "name", &v) || !str(v, name, sizeof(name))) {
            o.n = 0;
            rpc_error(&o, id, -32602, "params.name missing");
            answer(r, 200, &o);
            return;
        }
        size_t i = 0;
        while (i < TOOLS && strcmp(tools[i].name, name)) i++;
        if (i == TOOLS) {
            o.n = 0;
            rpc_error(&o, id, -32602, "unknown tool");
            answer(r, 200, &o);
            return;
        }
        member(params, "arguments", &args);
        put(&o, "{\"content\":[{\"type\":\"text\",\"text\":");
        size_t len;
        // the text right after what is there, then made a JSON string in place
        size_t cap = size - o.n - sizeof(tail_bad) - 64;
        bool ok;
        if (!strcmp(name, "cpm")) {
            ok = cpm_start(args, id, buf + o.n, cap, &len);
            if (ok) {                   // the answer comes when SAPI has said its part
                r->later = cpm_later;
                return;
            }
        } else {
            ok = tool_call(name, args, buf + o.n, cap, &len);
        }
        text_in_place(&o, len, sizeof(tail_bad));
        put(&o, ok ? tail_ok : tail_bad);
    } else {
        o.n = 0;
        rpc_error(&o, id, -32601, "method not found");
    }
    answer(r, 200, &o);
}
