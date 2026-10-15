// KOI-8cs2 <-> UTF-8 for file names, see koi8.h
// The table C0h-FFh is the one of SAPIemu (src/core/charset.cpp), read off the AND-1Z character generator.

#include <string.h>
#include "koi8.h"

// Unicode code points of C0h-FFh, 0 = undefined position in the character generator
static const uint16_t koi[64] = {
    0x0000, 0x00E1, 0x0000, 0x010D, 0x010F, 0x011B, 0x0155, 0x0000,     // C0  - á - č ď ě ŕ -
    0x00FC, 0x00ED, 0x016F, 0x013A, 0x013E, 0x00F6, 0x0148, 0x00F3,     // C8  ü í ů ĺ ľ ö ň ó
    0x00F4, 0x00E4, 0x0159, 0x0161, 0x0165, 0x00FA, 0x0000, 0x00E9,     // D0  ô ä ř š ť ú - é
    0x00E0, 0x00FD, 0x017E, 0x0000, 0x02C7, 0x0000, 0x00AC, 0x0000,     // D8  à ý ž - ˇ - ¬ -
    0x00B4, 0x00C1, 0x0000, 0x010C, 0x010E, 0x011A, 0x0154, 0x0000,     // E0  ´ Á - Č Ď Ě Ŕ -
    0x00DC, 0x00CD, 0x016E, 0x0139, 0x013D, 0x00D6, 0x0147, 0x00D3,     // E8  Ü Í Ů Ĺ Ľ Ö Ň Ó
    0x00D4, 0x00C4, 0x0158, 0x0160, 0x0164, 0x00DA, 0x0000, 0x00C9,     // F0  Ô Ä Ř Š Ť Ú - É
    0x00C0, 0x00DD, 0x017D, 0x0000, 0x0000, 0x0000, 0x0000, 0x0000,     // F8  À Ý Ž - - - - -
};

// ASCII form of U+00C0-U+017F (Latin-1 letters and Latin Extended-A): the base letter; '_' = none.
// Letters that need two characters (ß, æ, œ, þ, ĳ) are in 'two' below.
static const char base_c0[] = "AAAAAAACEEEEIIII" "DNOOOOOxOUUUUYTs" "aaaaaaaceeeeiiii" "dnooooo_ouuuuyty";
static const char base_100[] = "AaAaAaCcCcCcCcDd" "DdEeEeEeEeEeGgGg" "GgGgHhHhIiIiIiIi" "IiIiJjKkkLlLlLlL"
                               "lLlNnNnNnnNnOoOo" "OoOoRrRrRrSsSsSs" "SsTtTtTtUuUuUuUu" "UuUuWwYyYZzZzZzs";

static const struct { uint16_t cp; const char *ascii; } two[] = {
    {0x00C6, "AE"}, {0x00E6, "ae"}, {0x00DF, "ss"}, {0x00DE, "Th"}, {0x00FE, "th"},
    {0x0152, "OE"}, {0x0153, "oe"}, {0x0132, "IJ"}, {0x0133, "ij"},
    {0x2018, "'"}, {0x2019, "'"}, {0x201A, "'"}, {0x201C, "'"}, {0x201D, "'"}, {0x201E, "'"},
    {0x2013, "-"}, {0x2014, "-"}, {0x2026, "..."}, {0x00A0, " "},
};

static size_t put_utf8(uint32_t cp, char *out, size_t room) {
    if (cp < 0x80) {
        if (room < 1) return 0;
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        if (room < 2) return 0;
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (room < 3) return 0;
    out[0] = (char)(0xE0 | (cp >> 12));
    out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (char)(0x80 | (cp & 0x3F));
    return 3;
}

size_t koi8_to_utf8(const uint8_t *in, char *out, size_t size) {
    size_t n = 0;
    for (; *in && n + 1 < size; in++) {
        uint32_t cp = *in;
        if (cp >= 0xC0) {
            cp = koi[cp - 0xC0];
        } else if (cp >= 0x80) {
            cp = 0;
        }
        size_t k = put_utf8(cp ? cp : '_', out + n, size - 1 - n);
        if (k == 0) break;
        n += k;
    }
    out[n] = 0;
    return n;
}

// next code point of a UTF-8 string, advancing *s; malformed bytes give 0xFFFD
static uint32_t next_cp(const char **s) {
    const uint8_t *p = (const uint8_t *)*s;
    uint32_t c = *p++;
    int extra = 0;
    if (c >= 0xF0) { c &= 0x07; extra = 3; }
    else if (c >= 0xE0) { c &= 0x0F; extra = 2; }
    else if (c >= 0xC0) { c &= 0x1F; extra = 1; }
    else if (c >= 0x80) { *s = (const char *)p; return 0xFFFD; }
    while (extra--) {
        if ((*p & 0xC0) != 0x80) { *s = (const char *)p; return 0xFFFD; }
        c = (c << 6) | (*p++ & 0x3F);
    }
    *s = (const char *)p;
    return c;
}

size_t utf8_to_koi8(const char *in, uint8_t *out, size_t size) {
    size_t n = 0;
    while (*in && n + 1 < size) {
        uint32_t cp = next_cp(&in);
        if (cp >= 0x20 && cp < 0x7F) {
            out[n++] = (uint8_t)cp;
            continue;
        }
        int code = -1;                                  // 1. KOI-8cs2 has it
        for (int i = 0; i < 64; i++) {
            if (koi[i] == cp) { code = 0xC0 + i; break; }
        }
        if (code >= 0) {
            out[n++] = (uint8_t)code;
            continue;
        }
        const char *ascii = NULL;                       // 2. a sensible ASCII form
        for (size_t i = 0; i < sizeof(two) / sizeof(two[0]); i++) {
            if (two[i].cp == cp) { ascii = two[i].ascii; break; }
        }
        char one[2] = {0, 0};
        if (!ascii && cp >= 0xC0 && cp < 0x100) one[0] = base_c0[cp - 0xC0];
        if (!ascii && cp >= 0x100 && cp < 0x180) one[0] = base_100[cp - 0x100];
        if (!ascii && one[0]) ascii = one;
        if (!ascii) ascii = "_";                        // 3. anything else
        for (; *ascii && n + 1 < size; ascii++) {
            out[n++] = (uint8_t)*ascii;
        }
    }
    out[n] = 0;
    return n;
}

static uint8_t fold(uint8_t c) {
    if (c >= 'a' && c <= 'z') return (uint8_t)(c - 0x20);
    if (c >= 0xC0 && c <= 0xDF) return (uint8_t)(c + 0x20);    // Czech lower case C0-DF -> upper case E0-FF
    return c;
}

uint8_t koi8_plain(uint8_t c) {
    if (c >= 'a' && c <= 'z') return (uint8_t)(c - 0x20);
    if (c < 0xC0) return c;
    uint16_t cp = koi[c - 0xC0];
    char b = 0;
    if (cp >= 0xC0 && cp < 0x100) b = base_c0[cp - 0xC0];
    else if (cp >= 0x100 && cp < 0x180) b = base_100[cp - 0x100];
    if (b >= 'a' && b <= 'z') b = (char)(b - 0x20);
    return b && b != '_' ? (uint8_t)b : c;      // not a letter (semigraphics, signs): itself
}

int koi8_nplaincmp(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint8_t x = koi8_plain(a[i]), y = koi8_plain(b[i]);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
    return 0;
}

int koi8_ncasecmp(const uint8_t *a, const uint8_t *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint8_t x = fold(a[i]), y = fold(b[i]);
        if (x != y) return x < y ? -1 : 1;
        if (x == 0) return 0;
    }
    return 0;
}
