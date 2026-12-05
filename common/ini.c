// INI files on the SD card, see ini.h (from step 12_wifi)

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "ff.h"
#include "ini.h"

// What a line may start with before its text: blanks, and the UTF-8 BOM that some editors put at the start of the
// file (2026-12-05: a SECRET.INI made by hand must not lose its [wifi] on the first line)
#define LEAD " \t\xEF\xBB\xBF"

bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size) {
    static FIL f;                       // static: the core 0 stack is small
    if (f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    static char line[160];
    bool in_section = false, found = false;
    size_t sl = strlen(section), kl = strlen(key);
    while (!found && f_gets(line, sizeof(line), &f)) {
        char *p = line + strspn(line, LEAD);
        p[strcspn(p, "\r\n")] = '\0';
        if (*p == ';' || *p == '#' || *p == '\0') {
            continue;
        }
        if (*p == '[') {
            char *end = strchr(p, ']');
            in_section = end && (size_t)(end - p - 1) == sl && strncmp(p + 1, section, sl) == 0;
            continue;
        }
        char *eq = strchr(p, '=');
        if (!in_section || !eq) {
            continue;
        }
        char *k_end = eq;
        while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) k_end--;
        if ((size_t)(k_end - p) != kl || strncmp(p, key, kl) != 0) {
            continue;
        }
        char *v = eq + 1 + strspn(eq + 1, " \t");
        char *v_end = v + strlen(v);
        while (v_end > v && (v_end[-1] == ' ' || v_end[-1] == '\t')) v_end--;
        *v_end = '\0';
        size_t vl = strlen(v);
        if (vl >= 2 && ((v[0] == '"' && v[vl - 1] == '"') || (v[0] == '\'' && v[vl - 1] == '\''))) {
            v[vl - 1] = '\0';           // value in quotes: "..." or '...'
            v++;
        }
        strncpy(out, v, size - 1);
        out[size - 1] = '\0';
        found = true;
    }
    memset(line, 0, sizeof(line));      // the line may have held a password
    f_close(&f);
    return found;
}

void ini_strip_comment(char *v) {
    for (char *p = v; *p; p++) {
        if ((*p == ';' || *p == '#') && (p == v || p[-1] == ' ' || p[-1] == '\t')) {
            *p = '\0';
            break;
        }
    }
    size_t n = strlen(v);
    while (n && (v[n - 1] == ' ' || v[n - 1] == '\t')) v[--n] = '\0';
}

// "[name]" line? (spaces allowed before '[')
static bool section_line(const char *p, const char *section) {
    p += strspn(p, " \t");
    if (*p != '[') return false;
    const char *end = strchr(p, ']');
    size_t sl = strlen(section);
    return end && (size_t)(end - p - 1) == sl && strncasecmp(p + 1, section, sl) == 0;
}

// "key = ..." line for this key?
static bool key_line(const char *p, const char *key) {
    p += strspn(p, " \t");
    size_t kl = strlen(key);
    if (strncasecmp(p, key, kl) != 0) return false;
    p += kl;
    p += strspn(p, " \t");
    return *p == '=';
}

bool ini_nth(const char *path, const char *section, unsigned n, char *key, size_t ksize, char *val, size_t vsize) {
    static FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    static char line[160];
    bool in_section = false, found = false;
    while (!found && f_gets(line, sizeof(line), &f)) {
        char *p = line + strspn(line, LEAD);
        p[strcspn(p, "\r\n")] = '\0';
        if (*p == ';' || *p == '#' || *p == '\0') continue;
        if (*p == '[') {
            in_section = section_line(p, section);
            continue;
        }
        char *eq = strchr(p, '=');
        if (!in_section || !eq || n--) continue;        // not a key of the section, or not the n-th yet
        char *k_end = eq;
        while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) k_end--;
        *k_end = '\0';
        strncpy(key, p, ksize - 1);
        key[ksize - 1] = '\0';
        char *v = eq + 1 + strspn(eq + 1, " \t");
        ini_strip_comment(v);
        strncpy(val, v, vsize - 1);
        val[vsize - 1] = '\0';
        found = true;
    }
    memset(line, 0, sizeof(line));
    f_close(&f);
    return found;
}

bool ini_each(const char *path, const char *section, void (*cb)(const char *key, const char *value, void *ctx),
              void *ctx) {
    static FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    static char line[160];
    bool in_section = false;
    while (f_gets(line, sizeof(line), &f)) {
        char *p = line + strspn(line, LEAD);
        p[strcspn(p, "\r\n")] = '\0';
        if (*p == ';' || *p == '#' || *p == '\0') continue;
        if (*p == '[') {
            in_section = section_line(p, section);
            continue;
        }
        char *eq = strchr(p, '=');
        if (!in_section || !eq) continue;
        char *k_end = eq;
        while (k_end > p && (k_end[-1] == ' ' || k_end[-1] == '\t')) k_end--;
        *k_end = '\0';
        char *v = eq + 1 + strspn(eq + 1, " \t");      // the value as ini_get gives it: blanks and quotes off
        char *v_end = v + strlen(v);
        while (v_end > v && (v_end[-1] == ' ' || v_end[-1] == '\t')) v_end--;
        *v_end = '\0';
        size_t vl = strlen(v);
        if (vl >= 2 && ((v[0] == '"' && v[vl - 1] == '"') || (v[0] == '\'' && v[vl - 1] == '\''))) {
            v[vl - 1] = '\0';
            v++;
        }
        cb(p, v, ctx);
    }
    memset(line, 0, sizeof(line));      // the line may have held a password
    f_close(&f);
    return true;
}

// ---- rewriting a file: ini_set, ini_remove_section ----
//
// As MZPico rewrite_ini: line by line from path to path.TMP, which then takes its place. Nothing of the file is held
// in RAM, so it may be of any size (until 2026-10-19 the whole file was: 8.5 KB of static buffers, at most 4 KB).
// Every line keeps its own line end; a line longer than the buffer comes in pieces and only the first is looked at.

typedef struct {
    FIL f;
    char buf[256];
    UINT n, pos;
    FRESULT err;
} reader_t;

// the next piece of a line with its line end: the whole line, or size - 1 bytes of a longer one; 0 = the end
static size_t read_piece(reader_t *r, char *out, size_t size) {
    size_t len = 0;
    while (len + 1 < size) {
        if (r->pos == r->n) {
            r->pos = r->n = 0;
            if (r->err != FR_OK) break;
            r->err = f_read(&r->f, r->buf, sizeof(r->buf), &r->n);
            if (r->err != FR_OK || !r->n) break;
        }
        char c = r->buf[r->pos++];
        out[len++] = c;
        if (c == '\n') break;
    }
    out[len] = '\0';
    return len;
}

typedef struct {
    FIL f;
    FRESULT err;
    bool any;                           // something written
    char last;
} writer_t;

static void put(writer_t *w, const char *p, size_t n) {
    if (!n || w->err != FR_OK) return;
    UINT bw;
    w->err = f_write(&w->f, p, (UINT)n, &bw);
    if (w->err == FR_OK && bw != n) w->err = FR_DISK_ERR;
    w->any = true;
    w->last = p[n - 1];
}

static void put_s(writer_t *w, const char *s) {
    put(w, s, strlen(s));
}

static void put_kv(writer_t *w, const char *key, const char *value) {
    if (!value[0]) return;              // an empty value: the key goes
    put_s(w, key);
    put_s(w, "=");
    put_s(w, value);
    put_s(w, "\r\n");
}

static reader_t r;                      // static: the core 0 stack is small
static writer_t w;

// key NULL: the whole section goes (ini_remove_section); else as ini_set
static FRESULT rewrite(const char *path, const char *section, const char *key, const char *value) {
    static char line[160], tmp[64];
    snprintf(tmp, sizeof(tmp), "%.56s.TMP", path);
    FRESULT fr = f_open(&r.f, path, FA_READ);
    bool have = fr == FR_OK;
    if (!have && fr != FR_NO_FILE) return fr;
    if (!have && !key) return FR_OK;    // no file, no section to remove
    fr = f_open(&w.f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) {
        if (have) f_close(&r.f);
        return fr;
    }
    r.n = r.pos = 0;
    r.err = FR_OK;
    w.err = FR_OK;
    w.any = false;
    w.last = '\n';

    bool in_sec = false, done = false, seen = false, start = true, skip = false;
    unsigned held = 0;                  // blank lines held back at the end of the section (the new key goes before)
    size_t len;
    while (have && (len = read_piece(&r, line, sizeof(line))) > 0) {
        bool first = start;             // this piece starts a line
        start = line[len - 1] == '\n';
        if (!first) {                   // the rest of a long line
            if (!skip && !(in_sec && !key)) put(&w, line, len);
            continue;
        }
        skip = false;
        const char *t = line + strspn(line, LEAD);
        if (*t == '[') {
            if (key && in_sec && !done) {
                put_kv(&w, key, value);
                done = true;
            }
            bool next = section_line(t, section);
            if (key || !next) {         // removing: blank lines before the section wait for what follows it
                for (; held; held--) put_s(&w, "\r\n");
            }
            in_sec = next;
            seen |= in_sec;
            if (key || !in_sec) put(&w, line, len);
        } else if (in_sec && !key) {
            // the section goes, line by line
        } else if ((in_sec || !key) && (*t == '\r' || *t == '\n' || *t == '\0')) {
            held++;
        } else if (in_sec && !done && key_line(t, key)) {
            for (; held; held--) put_s(&w, "\r\n");
            const char *c = strchr(t, '=') + 1, *end = line + len;     // an inline comment stays in its column
            while (c < end && !((*c == ';' || *c == '#') && (c[-1] == ' ' || c[-1] == '\t'))) c++;
            if (value[0] && c < end && start) {
                size_t col = (size_t)(c - line), wd = strlen(key) + 1 + strlen(value);
                size_t clen = (size_t)(end - c);
                while (clen && (c[clen - 1] == '\r' || c[clen - 1] == '\n')) clen--;
                put_s(&w, key);
                put_s(&w, "=");
                put_s(&w, value);
                do { put_s(&w, " "); } while (++wd < col);
                put(&w, c, clen);
                put_s(&w, "\r\n");
            } else {
                put_kv(&w, key, value); // replaced, or dropped for an empty value
                skip = !start;          // the rest of a long old line goes with it
            }
            done = true;
        } else {
            for (; held; held--) put_s(&w, "\r\n");
            put(&w, line, len);
        }
    }
    if (key && in_sec && !done) {
        if (w.last != '\n') put_s(&w, "\r\n");
        put_kv(&w, key, value);
        done = true;
    }
    for (; held && !(in_sec && !key); held--) put_s(&w, "\r\n");
    if (key && !seen && value[0]) {
        if (w.last != '\n') put_s(&w, "\r\n");
        if (w.any) put_s(&w, "\r\n");   // a blank line before the new section
        put_s(&w, "[");
        put_s(&w, section);
        put_s(&w, "]\r\n");
        put_kv(&w, key, value);
    }
    memset(line, 0, sizeof(line));      // the line may have held a password
    memset(r.buf, 0, sizeof(r.buf));
    if (have) f_close(&r.f);
    FRESULT fc = f_close(&w.f);
    memset(&r.f, 0, sizeof(r.f));       // and the sector buffers of FatFs in them
    memset(&w.f, 0, sizeof(w.f));
    fr = r.err != FR_OK ? r.err : w.err != FR_OK ? w.err : fc;
    if (fr == FR_OK && !key && !seen) {     // nothing removed: the file stays as it was
        f_unlink(tmp);
        return FR_OK;
    }
    if (fr == FR_OK && have) fr = f_unlink(path);
    if (fr == FR_OK) fr = f_rename(tmp, path);
    if (fr != FR_OK) f_unlink(tmp);
    return fr;
}

FRESULT ini_set(const char *path, const char *section, const char *key, const char *value) {
    return rewrite(path, section, key, value ? value : "");
}

FRESULT ini_remove_section(const char *path, const char *section) {
    return rewrite(path, section, NULL, "");
}

FRESULT ini_copy(const char *from, const char *to) {
    FRESULT fr = f_open(&r.f, from, FA_READ);
    if (fr != FR_OK) return fr;
    fr = f_open(&w.f, to, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) {
        f_close(&r.f);
        return fr;
    }
    UINT n, bw;
    while ((fr = f_read(&r.f, r.buf, sizeof(r.buf), &n)) == FR_OK && n) {
        fr = f_write(&w.f, r.buf, n, &bw);
        if (fr == FR_OK && bw != n) fr = FR_DISK_ERR;
        if (fr != FR_OK) break;
    }
    memset(r.buf, 0, sizeof(r.buf));
    f_close(&r.f);
    FRESULT fc = f_close(&w.f);
    return fr != FR_OK ? fr : fc;
}
