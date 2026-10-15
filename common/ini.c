// INI files on the SD card, see ini.h (from step 12_wifi)

#include <string.h>
#include "ff.h"
#include "ini.h"

bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size) {
    static FIL f;                       // static: the core 0 stack is small
    if (f_open(&f, path, FA_READ) != FR_OK) {
        return false;
    }
    static char line[160];
    bool in_section = false, found = false;
    size_t sl = strlen(section), kl = strlen(key);
    while (!found && f_gets(line, sizeof(line), &f)) {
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
