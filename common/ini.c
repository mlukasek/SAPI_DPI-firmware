// INI files on the SD card, see ini.h (from step 12_wifi)

#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "ff.h"
#include "ini.h"
#include "cards.h"

bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size) {
    static FIL f;                       // static: the core 0 stack is small
    if (f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    static char line[160];
    bool in_section = false, found = false;
    size_t sl = strlen(section), kl = strlen(key);
    while (!found && f_gets(line, sizeof(line), &f)) {
        cards_rt_poll();                // a long DPI.INI takes tens of ms (cards.h)
        char *p = line + strspn(line, " \t");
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
        cards_rt_poll();
        char *p = line + strspn(line, " \t");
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

// As MZPico rewrite_ini: inside [section] the first "key=" line is replaced (dropped for an empty value), else
// "key=value" goes after the last line of the section; a missing section is added at the end. Everything else is
// copied as it is. Written to path.TMP and swapped in. Files above INI_MAX_SIZE are refused.
#define INI_MAX_SIZE 4096
FRESULT ini_set(const char *path, const char *section, const char *key, const char *value) {
    static char in[INI_MAX_SIZE + 1], out[INI_MAX_SIZE + 256];
    static FIL f;
    FILINFO fi;
    size_t sz = 0;
    FRESULT fr = f_stat(path, &fi);
    if (fr == FR_OK) {
        if (fi.fsize > INI_MAX_SIZE) return FR_DENIED;
        UINT br;
        fr = f_open(&f, path, FA_READ);
        if (fr != FR_OK) return fr;
        fr = f_read(&f, in, (UINT)fi.fsize, &br);
        f_close(&f);
        if (fr != FR_OK || br != fi.fsize) return fr != FR_OK ? fr : FR_DISK_ERR;
        sz = br;
    } else if (fr != FR_NO_FILE) {
        return fr;
    }
    in[sz] = '\0';

    size_t o = 0, kl = strlen(key), vl = strlen(value);
    bool ovf = false, in_sec = false, done = false, seen = false;
    size_t held = 0;                    // blank lines held back at the end of the section (the new key goes before)
    #define EMIT(p, n) do { size_t n_ = (n); if (o + n_ <= sizeof(out)) { memcpy(out + o, (p), n_); o += n_; } \
                            else ovf = true; } while (0)
    #define FLUSH() do { while (held) { EMIT("\r\n", 2); held--; } } while (0)
    #define EMIT_KV() do { if (vl) { EMIT(key, kl); EMIT("=", 1); EMIT(value, vl); EMIT("\r\n", 2); } \
                           done = true; } while (0)
    for (char *p = in; *p;) {
        char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p + 1) : strlen(p);
        const char *t = p + strspn(p, " \t");
        if (*t == '[') {
            if (in_sec && !done) EMIT_KV();
            FLUSH();
            in_sec = section_line(t, section);
            seen |= in_sec;
            EMIT(p, len);
        } else if (in_sec && (*t == '\r' || *t == '\n' || *t == '\0')) {
            held++;
        } else if (in_sec && !done && key_line(t, key)) {
            FLUSH();
            const char *c = strchr(t, '=') + 1, *end = p + len;      // an inline comment stays in its column
            while (c < end && !((*c == ';' || *c == '#') && (c[-1] == ' ' || c[-1] == '\t'))) c++;
            if (vl && c < end) {
                size_t col = (size_t)(c - p), w = kl + 1 + vl;
                size_t clen = (size_t)(end - c);
                while (clen && (c[clen - 1] == '\r' || c[clen - 1] == '\n')) clen--;
                EMIT(key, kl);
                EMIT("=", 1);
                EMIT(value, vl);
                do { EMIT(" ", 1); } while (++w < col);
                EMIT(c, clen);
                EMIT("\r\n", 2);
                done = true;
            } else {
                EMIT_KV();              // replaced, or dropped for an empty value
            }
        } else {
            FLUSH();
            EMIT(p, len);
        }
        p += len;
    }
    if (in_sec && !done) {
        if (o && out[o - 1] != '\n') EMIT("\r\n", 2);
        EMIT_KV();
    }
    FLUSH();
    if (!seen && vl) {
        if (o && out[o - 1] != '\n') EMIT("\r\n", 2);
        if (o) EMIT("\r\n", 2);         // a blank line before the new section
        EMIT("[", 1);
        EMIT(section, strlen(section));
        EMIT("]\r\n", 3);
        EMIT_KV();
    }
    #undef EMIT
    #undef FLUSH
    #undef EMIT_KV
    if (ovf) return FR_DENIED;

    static char tmp[64];
    snprintf(tmp, sizeof(tmp), "%.56s.TMP", path);
    fr = f_open(&f, tmp, FA_WRITE | FA_CREATE_ALWAYS);
    if (fr != FR_OK) return fr;
    UINT bw;
    fr = f_write(&f, out, (UINT)o, &bw);
    FRESULT fc = f_close(&f);
    if (fr == FR_OK && bw != o) fr = FR_DISK_ERR;
    if (fr == FR_OK) fr = fc;
    if (fr == FR_OK) {
        fr = f_unlink(path);
        if (fr == FR_NO_FILE) fr = FR_OK;
    }
    if (fr == FR_OK) fr = f_rename(tmp, path);
    if (fr != FR_OK) f_unlink(tmp);
    return fr;
}
