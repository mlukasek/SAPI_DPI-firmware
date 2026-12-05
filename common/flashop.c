// Erasing and programming the flash while SAPI runs, the partitions of the flash and buying a new firmware
// (flashop.h, docs/plan.md point 18).

#include "flashop.h"

#include <stdlib.h>
#include <string.h>

#include "pico/stdlib.h"
#include "pico/bootrom.h"
#include "boot/picobin.h"
#include "hardware/dma.h"
#include "hardware/flash.h"
#include "hardware/sync.h"
#include "config.h"
#include "devio.h"
#include "web.h"                    // web_crc32: when no DMA channel is free
#if defined(DPI_BOARD_DPI1)
#include "sniffer.h"
#endif

#define PARK_WAIT_US 20000u             // core 1 ends the cycle it serves; a handler takes microseconds
#define QUIET_US     100000u            // the bus watchdog stays quiet this long after an operation
#define BUY_AFTER_US 3000000u           // a firmware started by an update is bought after 3 s of the main loop
#define BUY_RETRY_US 250000u            // a buy that failed (core 1 waited for core 0): again a moment later,
#define BUY_GIVE_UP_US 10000000u        // for 10 s; the bootrom waits 16.7 s from the boot
#define WORKAREA     3264u              // the bootrom wants this for loading the partition table

volatile bool flashop_park_req;
const char flashop_err_core1[] = "core 1 did not stop";
static volatile bool parked;
static volatile bool busy, ran;
static bool hold_all;                   // flashop_hold_sapi: the Z80 stays held between the operations
static bool core1_up;                   // devio_start ran: core 1 must park for every operation
static bool bought;                     // a firmware started by an update bought itself in this run
static uint32_t n_ops, max_hold_us, last_op_us, last_end;
static flashop_layout_t layout;
static bool buy_due;
static uint32_t loop_t0, buy_next;
static bool reset_due;                  // a buy with SAPI held (DRAM, memory window): reset SAPI (flashop_take_reset)
extern char __flash_binary_end;

// Core 1, from its loop (flashop_core1_check): stand still in RAM until core 0 is done with the flash. Interrupts
// off: a handler of core 1 in the flash would end in a bus error now.
void __not_in_flash_func(flashop_core1_park)(void) {
    uint32_t s = save_and_disable_interrupts();
    parked = true;
    while (flashop_park_req) tight_loop_contents();
    parked = false;
    restore_interrupts(s);
}

// The work done while nothing may run from the flash: with interrupts off, in RAM (the SDK functions are in RAM,
// the bootrom ones in ROM)
typedef struct {
    int kind;                           // 0 erase, 1 program, 2 explicit buy
    uint32_t off, len;
    const uint8_t *data;
    rom_explicit_buy_fn buy;
    int rc;
} work_t;

static void __not_in_flash_func(work_now)(work_t *w) {
    uint32_t s = save_and_disable_interrupts();
    if (w->kind == 0) flash_range_erase(w->off, w->len);
    else if (w->kind == 1) flash_range_program(w->off, w->data, w->len);
    else w->rc = w->buy((uint8_t *)w->data, w->len);
    restore_interrupts(s);
}

// one operation with the Z80 held and core 1 parked
static const char *with_flash(work_t *w) {
    busy = true;
    uint32_t t0 = time_us_32();
    if (!hold_all) devio_hold_z80(true);
    busy_wait_us(3);                    // the Z80 ends the bus cycle it is in, the next one waits
    flashop_park_req = core1_up;        // before devio_start (the update at the start) core 1 does not run yet
    while (core1_up && !parked && time_us_32() - t0 < PARK_WAIT_US) tight_loop_contents();
    const char *err = NULL;
    if (parked || !core1_up) {
        uint32_t t1 = time_us_32();
        work_now(w);
        last_op_us = time_us_32() - t1;
        n_ops++;
    } else {
        err = flashop_err_core1;        // it waits for core 0 (a block of a RAM disk ...): a later pass
    }
    flashop_park_req = false;
    if (!hold_all) devio_hold_z80(false);
    uint32_t held = time_us_32() - t0;
    if (held > max_hold_us) max_hold_us = held;
    last_end = time_us_32();
    ran = true;
    busy = false;
    return err;
}

static const char *check(uint32_t off, uint32_t len, uint32_t unit) {
    if (off % unit || len % unit) return "not whole sectors or pages";
    if (off + len > PICO_FLASH_SIZE_BYTES || off + len < off) return "beyond the end of the flash";
    if (layout.run_end && off < layout.run_end && off + len > layout.run_start) return "that is the running firmware";
    if (layout.count && off < FLASHOP_PT_END) return "that is the partition table";
#if defined(DPI_BOARD_DPI1)
    // core 1 keeps the memory window and the RAM-1V in step with the map of SAPI (win_check): not while it stands
    if (dpi1_win_active() && !hold_all) return "not while the memory window or the RAM-1V of the DPI-1 is mapped";
#endif
    return NULL;
}

bool flashop_erase(uint32_t off, uint32_t len, const char **err) {
    const char *e = check(off, len, FLASHOP_SECTOR);
    for (uint32_t a = off; !e && a < off + len; a += FLASHOP_SECTOR) {
        work_t w = {.kind = 0, .off = a, .len = FLASHOP_SECTOR};
        e = with_flash(&w);
    }
    if (err) *err = e;
    return !e;
}

bool flashop_program(uint32_t off, const uint8_t *data, uint32_t len, const char **err) {
    const char *e = check(off, len, FLASHOP_PAGE);
    if (!e && (uintptr_t)data < SRAM_BASE) e = "the data must be in RAM";
    for (uint32_t done = 0; !e && done < len;) {
        uint32_t n = len - done > FLASHOP_SECTOR ? FLASHOP_SECTOR : len - done;
        work_t w = {.kind = 1, .off = off + done, .len = n, .data = data + done};
        e = with_flash(&w);
        done += n;
    }
    if (err) *err = e;
    return !e;
}

bool flashop_quiet(void) {
    return busy || hold_all || (ran && time_us_32() - last_end < QUIET_US);
}

void flashop_hold_sapi(bool on) {
    if (on == hold_all) return;
    if (on) {
        devio_hold_z80(true);
        hold_all = true;
    } else {
        hold_all = false;
        devio_hold_z80(false);
        last_end = time_us_32();        // the watchdog keeps quiet a moment longer
        ran = true;
    }
}

void flashop_stats(uint32_t *ops, uint32_t *max_hold, uint32_t *last_us) {
    *ops = n_ops;
    *max_hold = max_hold_us;
    *last_us = last_op_us;
}

uint32_t flashop_image_end(void) {
    uint32_t end = (uint32_t)(uintptr_t)&__flash_binary_end - XIP_BASE;
    return (end + FLASHOP_SECTOR - 1u) & ~(FLASHOP_SECTOR - 1u);
}

const uint8_t *flashop_phys(uint32_t off) {
    return (const uint8_t *)(XIP_NOCACHE_NOALLOC_NOTRANSLATE_BASE + off);
}

bool flashop_buy_pending(void) {
    return buy_due;
}

const flashop_layout_t *flashop_layout(void) {
    return &layout;
}

// The partition table and the boot as the bootrom saw them (firmware/partitions.json, docs/plan.md point 18)
void flashop_init(void) {
    boot_info_t bi;
    memset(&layout, 0, sizeof(layout));
    layout.boot = -1;
    if (rom_get_boot_info(&bi)) {
        layout.boot = bi.partition;
        layout.boot_type = bi.boot_type & ~BOOT_TYPE_CHAINED_FLAG;
        layout.tbyb = bi.tbyb_and_update_info;
    }
    uint32_t buf[3 + 2 * FLASHOP_PARTS];
    uint32_t flags = PT_INFO_PT_INFO | PT_INFO_PARTITION_LOCATION_AND_FLAGS;
    int rc = rom_get_partition_table_info(buf, count_of(buf), flags);
    if (rc == PICO_ERROR_NO_DATA) {             // not loaded by this boot (a debug probe reset): load it
        uint8_t *wa = malloc(WORKAREA);
        if (wa) {
            rom_load_partition_table(wa, WORKAREA, false);
            free(wa);
            rc = rom_get_partition_table_info(buf, count_of(buf), flags);
        }
    }
    if (rc >= 3 && (buf[0] & flags) == flags) {
        uint32_t n = buf[1] & 0xFFu;
        for (uint32_t i = 0; i < n && i < FLASHOP_PARTS && 3u + 2u * i + 1u < (uint32_t)rc; i++) {
            uint32_t loc = buf[4 + 2 * i];
            layout.first[i] = ((loc & PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_BITS) >>
                               PICOBIN_PARTITION_LOCATION_FIRST_SECTOR_LSB) * FLASHOP_SECTOR;
            layout.end[i] = (((loc & PICOBIN_PARTITION_LOCATION_LAST_SECTOR_BITS) >>
                              PICOBIN_PARTITION_LOCATION_LAST_SECTOR_LSB) + 1u) * FLASHOP_SECTOR;
            layout.count = (int)i + 1;
        }
    }
    if (layout.count && layout.boot >= 0 && layout.boot < layout.count) {
        layout.run_start = layout.first[layout.boot];
        layout.run_end = layout.end[layout.boot];
    } else {                                    // no partitions: the firmware lies from the start of the flash
        layout.run_start = 0;
        layout.run_end = flashop_image_end();
    }
    if (layout.boot_type == BOOT_TYPE_FLASH_UPDATE) {
        buy_due = true;
        config_log("firmware: started by an update (partition %c), bought in the start gate of a cold start, "
                   "else after %u s of the main loop",
                   layout.boot >= 0 ? 'A' + layout.boot : '?', (unsigned)(BUY_AFTER_US / 1000000u));
    }
}

// One try to buy the firmware started by an update. NULL: bought (bought = true, buy_due = false).
static const char *buy_now(void) {
#if defined(DPI_TEST_NO_BUY)
    // a test build (cmake -DDPI_TEST_NO_BUY=1): never buys, the bootrom must go back after 16.7 s
    buy_due = false;                    // no retries either
    config_log("firmware: a test build that does not buy itself: the old firmware comes back in a moment");
    return "a test build";
#endif
    uint8_t *buf = aligned_alloc(4, FLASHOP_SECTOR);    // the bootrom rewrites the sector of the buy flag through it
    if (!buf) return "no RAM for the buy";
    work_t w = {.kind = 2, .data = buf, .len = FLASHOP_SECTOR,
                .buy = (rom_explicit_buy_fn)rom_func_lookup(ROM_FUNC_EXPLICIT_BUY)};
    const char *e = with_flash(&w);
    free(buf);
    boot_info_t bi;
    if (rom_get_boot_info(&bi)) layout.tbyb = bi.tbyb_and_update_info;
    if (e) return e;
    if (w.rc) return "the bootrom refused";
    bought = true;
    buy_due = false;
    return NULL;
}

static void log_bought(const char *how) {
    config_log("firmware: bought%s%s, it stays%s", how[0] ? " " : "", how,
               layout.tbyb & BOOT_TBYB_AND_UPDATE_FLAG_OTHER_ERASED ?
               "; the other partition erased (the old firmware is gone)" : "");
}

// main.c, the start gate of a cold start (a held update starts the new firmware so): SAPI stands anyway and is reset
// right after, so the buy costs it nothing, and a Z80 with DRAM or the mapped memory of the DPI-1 does not stand again
// 3 s later (code review 2026-12-04). The cards and core 1 run: a proper start. Failed: the main loop tries again.
void flashop_buy_in_gate(void) {
    if (!buy_due) return;
    const char *e = buy_now();
    if (!e) log_bought("in the start gate");
    else if (buy_due) config_log("firmware: buying in the start gate failed (%s), the main loop tries again", e);
}

// From the main loop: a firmware started by an update is bought once it has run properly for a while (Martin
// 2026-12-04: right after a proper start, the card must work without Wi-Fi too). Until then the bootrom would go
// back to the old one after 16.7 s (try before you buy). A failed try (core 1 waited for core 0) is repeated.
void flashop_poll(void) {
    if (!buy_due) return;
    uint32_t now = time_us_32();
    if (!loop_t0) loop_t0 = now | 1u;
    if (now - loop_t0 < BUY_AFTER_US) return;
    if (buy_next && (int32_t)(now - buy_next) < 0) return;
    // DRAM in the rack or the memory of the DPI-1 mapped: SAPI held for the buy and reset after it, as for the update
    bool hold = dpi_config.dram;
#if defined(DPI_BOARD_DPI1)
    hold = hold || dpi1_win_active();
#endif
    if (hold) flashop_hold_sapi(true);
    const char *e = buy_now();
    if (hold) {
        flashop_hold_sapi(false);
        reset_due = true;
    }
    if (!e) {
        log_bought(hold ? "with SAPI held (DRAM or the memory of the DPI-1), SAPI reset" : "");
        return;
    }
    if (!buy_due) return;               // a test build that never buys: logged already
    if (now - loop_t0 < BUY_AFTER_US + BUY_GIVE_UP_US) {
        if (!buy_next) config_log("firmware: buying failed (%s), trying again", e);
        buy_next = (now + BUY_RETRY_US) | 1u;
        return;
    }
    buy_due = false;
    config_log("firmware: buying failed (%s): the old firmware comes back at the next start", e);
}

bool flashop_take_reset(void) {
    bool r = reset_due;
    reset_due = false;
    return r;
}

void flashop_core1_started(void) {
    core1_up = true;
}

bool flashop_bought(void) {
    return bought;
}

// CRC32 as zip (web_crc32) by the DMA sniffer: the flash is read at the speed of the XIP, the CPU does nothing
// (the quick check of the automatic update at every start, fwupdate.c). len: whole words.
uint32_t flashop_crc32(const void *src, uint32_t len) {
    int ch = (len & 3u) ? -1 : dma_claim_unused_channel(false);
    if (ch < 0) return web_crc32(0, src, len);
    static uint32_t sink;
    dma_channel_config c = dma_channel_get_default_config((uint)ch);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_32);
    channel_config_set_read_increment(&c, true);
    channel_config_set_write_increment(&c, false);
    channel_config_set_sniff_enable(&c, true);
    dma_sniffer_set_data_accumulator(0xFFFFFFFFu);
    dma_sniffer_set_byte_swap_enabled(false);
    dma_sniffer_set_output_reverse_enabled(true);
    dma_sniffer_set_output_invert_enabled(true);
    dma_sniffer_enable((uint)ch, DMA_SNIFF_CTRL_CALC_VALUE_CRC32R, false);
    dma_channel_configure((uint)ch, &c, &sink, src, len / 4u, true);
    dma_channel_wait_for_finish_blocking((uint)ch);
    uint32_t crc = dma_sniffer_get_data_accumulator();
    dma_sniffer_disable();
    dma_channel_unclaim((uint)ch);
    return crc;
}
