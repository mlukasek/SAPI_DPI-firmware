// Short messages of the DPI, see notice.h.
//
// The displays the DPI can write, in order: the first one [bench] lists gets the message. Another card (CGA-1V, a
// later graphics card) gets an entry in displays[] with a function that shows a line of text and takes it back
// (text NULL). The DPI-1L has no bus master into the memory: console and log only.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "config.h"
#include "dpi_bus.h"
#include "notice.h"
#if defined(DPI_BOARD_DPI1)
#include "sapimem.h"
#endif

typedef struct {
    const char *card;                   // as [bench] names it
    const char *(*say)(const char *text);   // NULL text: the line back; returns an error or NULL
} display_t;

static const display_t displays[] = {
#if defined(DPI_BOARD_DPI1)
    {"AND-1V", sapimem_say},            // the top line of the text screen (F800h)
#endif
    {NULL, NULL},
};

static const display_t *shown;
static uint32_t until_ms;

// [bench] lists the card (ports=, write= or other=; "AND-1V:..." or "AND-1V")
static bool bench_has(const char *card) {
    static const char *const keys[] = {"ports", "write", "other"};
    static char v[256];
    size_t n = strlen(card);
    for (int k = 0; k < 3; k++) {
        if (!config_get("bench", keys[k], v, sizeof(v))) continue;
        char *rest = NULL;
        for (char *item = strtok_r(v, ", ", &rest); item; item = strtok_r(NULL, ", ", &rest)) {
            if (!strncasecmp(item, card, n) && (!item[n] || item[n] == ':')) return true;
        }
    }
    return false;
}

const char *notice_show(const char *text, uint32_t ms) {
    printf("\n[DPI] %s\n", text);
    config_log("message: %s", text);
    if (shown) shown->say(NULL);                            // the old one first
    shown = NULL;
    if (!dpi_bus_sapi_running()) return NULL;
    for (const display_t *d = displays; d->card; d++) {
        if (!bench_has(d->card)) continue;
        if (d->say(text)) return NULL;                      // the bus master could not: console and log only
        shown = d;
        until_ms = to_ms_since_boot(get_absolute_time()) + ms;
        return d->card;
    }
    return NULL;
}

void notice_poll(void) {
    if (!shown || (int32_t)(to_ms_since_boot(get_absolute_time()) - until_ms) < 0) return;
    if (dpi_bus_sapi_running()) shown->say(NULL);
    shown = NULL;
}
