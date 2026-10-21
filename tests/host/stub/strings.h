// The PC stand-in of strings.h (MSVC has none) for the host tests.
#pragma once
#include <string.h>
#define strcasecmp _stricmp
#define strncasecmp _strnicmp
static inline char *strsep(char **s, const char *delim) {
    char *t = *s;
    if (!t) return NULL;
    char *e = t + strcspn(t, delim);
    *s = *e ? e + 1 : NULL;
    *e = 0;
    return t;
}
