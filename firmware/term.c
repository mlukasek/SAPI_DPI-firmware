// The DPI's own terminal, see term.h.

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "koi8.h"
#include "term.h"

// a part of the name, without regard to case
static bool has(const char *name, const char *part) {
    size_t n = strlen(part);
    for (; *name; name++) {
        size_t i = 0;
        while (i < n && name[i] && tolower((unsigned char)name[i]) == tolower((unsigned char)part[i])) i++;
        if (i == n) return true;
    }
    return false;
}

serline_t *term_line(const char *which) {
    if (!which || !which[0]) return serline_tapped() ? serline_tapped() : serline_get(0);
    bool digits = true;
    for (const char *p = which; *p; p++) digits = digits && isdigit((unsigned char)*p);
    if (digits) return serline_get(atoi(which) - 1);
    for (int i = 0; i < serline_count(); i++) {
        if (has(serline_get(i)->label, which)) return serline_get(i);
    }
    return NULL;
}

// Character by character: ASCII as it is (control keys too: utf8_to_koi8 makes them '_'), one of more bytes through
// utf8_to_koi8 (its KOI-8cs2 letter, or an ASCII form); a character whose keys do not all fit is not taken.
size_t term_type(const char *utf8, size_t n) {
    size_t taken = 0;
    for (size_t i = 0; i < n;) {
        uint8_t k[8];
        size_t m = 0, l = 1;
        uint8_t b = (uint8_t)utf8[i];
        if (b < 0x80) {
            if (b) k[m++] = b;          // NUL: no key (Ctrl+@ cannot be typed)
        } else {
            char ch[5] = {(char)b};
            while (i + l < n && l < 4 && ((uint8_t)utf8[i + l] & 0xC0) == 0x80) {
                ch[l] = utf8[i + l];
                l++;
            }
            ch[l] = 0;
            m = utf8_to_koi8(ch, k, sizeof(k));
        }
        if (serline_tap_room() < m) break;
        serline_tap_keys(k, m);
        i += l;
        taken++;
    }
    return taken;
}

// one byte of the card as UTF-8 (KOI-8cs2 letters; semigraphics 80h-BFh as '_')
static size_t utf8_of(uint8_t b, char *u) {
    uint8_t in[2] = {b, 0};
    return koi8_to_utf8(in, u, 5);
}

size_t term_json(uint32_t *from, bool *lost, char *out, size_t size) {
    size_t n = 0;
    uint8_t b;
    bool l;
    serline_tap_read(from, &b, 0, lost);        // only the start: *from past what the ring has lost
    out[n++] = '"';
    while (n + 8 < size) {
        uint32_t at = *from;
        if (!serline_tap_read(from, &b, 1, &l)) break;
        char u[8];                      // "\u001b" and its 0
        size_t k;
        if (b == '"' || b == '\\') {
            u[0] = '\\';
            u[1] = (char)b;
            k = 2;
        } else if (b < 0x20 || b == 0x7F) {
            k = (size_t)snprintf(u, sizeof(u), "\\u%04x", b);
        } else {
            k = utf8_of(b, u);
        }
        if (n + k + 2 > size) {
            *from = at;
            break;
        }
        memcpy(out + n, u, k);
        n += k;
    }
    out[n++] = '"';
    out[n] = 0;
    return n;
}

size_t term_plain(uint32_t *from, bool *lost, char *out, size_t size) {
    size_t n = 0;
    uint8_t b;
    bool l;
    serline_tap_read(from, &b, 0, lost);
    while (n + 6 < size && serline_tap_read(from, &b, 1, &l)) {
        if (b == '\n') {
            out[n++] = '\n';
        } else if (b == '\b') {         // the last character back, a whole UTF-8 one, not past a line
            while (n && (out[n - 1] & 0xC0) == 0x80) n--;
            if (n && out[n - 1] != '\n') n--;
        } else if (b == '\t' || (b >= 0x20 && b != 0x7F)) {
            n += utf8_of(b, out + n);
        }
    }
    out[n] = 0;
    return n;
}

bool term_at_prompt(void) {
    uint32_t c = serline_tap_count(), from = c > 8 ? c - 8 : 0;
    uint8_t t[8];
    bool lost;
    size_t n = serline_tap_read(&from, t, sizeof(t), &lost);
    while (n && t[n - 1] == ' ') n--;
    return n >= 3 && t[n - 1] == '>' && t[n - 2] >= 'A' && t[n - 2] <= 'P' && (t[n - 3] == '\n' || t[n - 3] == '\r');
}
