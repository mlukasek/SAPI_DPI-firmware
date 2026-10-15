// DPP-1, see dpp1.h. Ports of the card: devio handlers on core 1, every 8255 access under the lock it shares with
// the PMD32-SD on core 0.

#include <stdio.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "devio.h"
#include "dpi_lock.h"
#include "i8255.h"
#include "config.h"
#include "cards.h"
#include "dpp1.h"

#define SECTION "card.dpp"

static i8255_t ppi[2];
static dpi_lock_t lock;
static uint8_t base = 0x28;
static int pmd_channel = 2;             // 1, 2, 0 = none
static bool on;

static uint8_t __not_in_flash_func(dpp_read)(uint8_t port) {
    dpi_lock(&lock);
    uint8_t v = i8255_read(&ppi[(port >> 2) & 1], port & 3);
    dpi_unlock(&lock);
    return v;
}

static void __not_in_flash_func(dpp_write)(uint8_t port, uint8_t data) {
    dpi_lock(&lock);
    i8255_write(&ppi[(port >> 2) & 1], port & 3, data);
    dpi_unlock(&lock);
}

void dpp1_reset(void) {
    if (!on) return;
    dpi_lock(&lock);
    i8255_reset(&ppi[0]);
    i8255_reset(&ppi[1]);
    dpi_unlock(&lock);
}

bool dpp1_init(void) {
    static char v[40];
    uint32_t n;
    if (!config_get(SECTION, "type", v, sizeof(v))) return false;
    if (strcasecmp(v, "DPP-1") != 0) {
        config_log("DPI.INI [" SECTION "] type=%s: only DPP-1 here, card off", v);
        return false;
    }
    if (config_get(SECTION, "enable", v, sizeof(v)) && (v[0] == '0' || !strcasecmp(v, "no") || !strcasecmp(v, "off")))
        return false;
    if (config_get(SECTION, "base", v, sizeof(v))) {
        if (config_num(v, 0x38, &n) && (n & 7) == 0) base = (uint8_t)n;
        else config_log("DPI.INI [" SECTION "] base=%s: 00h-38h in steps of 8 (switch S1), 28h kept", v);
    }
    if (config_get(SECTION, "pmd_channel", v, sizeof(v))) {
        if (v[0] >= '0' && v[0] <= '2' && !v[1]) pmd_channel = v[0] - '0';
        else config_log("DPI.INI [" SECTION "] pmd_channel=%s: 0, 1 or 2; 2 kept", v);
    }
    i8255_init(&ppi[0]);
    i8255_init(&ppi[1]);
    on = true;
    if (pmd_channel) {
        char where[24];
        snprintf(where, sizeof(where), "DPP-1 %02Xh", base + 4 * (pmd_channel - 1));
        if (!pmd32_connect(&ppi[pmd_channel - 1], &lock, where)) pmd_channel = 0;
    }
    devio_map(base, (uint8_t)(base + 7), dpp_read, dpp_write, DEVIO_WRITE_WAIT);
    config_log("DPP-1 on %02Xh-%02Xh%s", base, base + 7, pmd_channel ? ", PMD32-SD connected" : "");
    return true;
}

void dpp1_print(void) {
    if (!on) {
        printf("DPP-1: off\n");
        return;
    }
    printf("DPP-1 on %02Xh-%02Xh", base, base + 7);
    for (int ch = 0; ch < 2; ch++) {
        dpi_lock(&lock);
        i8255_t c = ppi[ch];
        dpi_unlock(&lock);
        printf(", channel %d: CW %02X%s", ch + 1, c.ctrl, pmd_channel == ch + 1 ? " (PMD32-SD)" : "");
        if (pmd_channel == ch + 1) printf(" /OBF %d IBF %d INTE1 %d INTE2 %d", !c.obf_a, c.ibf_a, c.inte1, c.inte2);
    }
    printf("\n");
}
