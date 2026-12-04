// A new firmware from a UF2 file on the SD card into the other partition (fwupdate.h, docs/plan.md point 18).

#include "fwupdate.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "pico/stdlib.h"
#include "boot/picobin.h"
#include "boot/bootrom_constants.h"
#include "boot/picoboot_constants.h"
#include "pico/bootrom.h"
#include "hardware/watchdog.h"
#include "dpi_bus.h"
#include "ff.h"
#include "board.h"
#include "config.h"
#include "flashop.h"
#include "repo.h"
#include "usb.h"
#include "web.h"                    // web_crc32
#if defined(DPI_BOARD_DPI1)
#include "sniffer.h"
#endif

#define MARK_PREFIX "DPI-FIRMWARE;"
// The mark of this firmware: an update for the other board, or from before this mark, is refused
const char fwupdate_mark_text[] __attribute__((used)) = MARK_PREFIX DPI_BOARD_NAME ";" DPI_VERSION_TEXT ";";

#define UF2_MAGIC0      0x0A324655u
#define UF2_MAGIC1      0x9E5D5157u
#define UF2_MAGIC_END   0x0AB16F30u
#define UF2_FLAG_NOT_MAIN 0x00000001u
#define UF2_FLAG_FAMILY 0x00002000u
#define FAMILY_ARM_S    0xE48BFF59u     // rp2350-arm-s: the firmware; others (absolute: the E10 block) are skipped
#define PAGE            256u
#define CHECK_BLOCKS    8               // blocks read per pass of the main loop while checking
#define WRITE_PAGES     4               // pages written per pass
// The automatic update at the start of the DPI (as the unicard.app of Unicard; Martin 2026-12-04): the firmware of
// this file is written when it differs from the running one in any byte; once it runs, the file becomes .OLD
#define AUTO_PATH       "/DPI/UPDATE/" DPI_BOARD_NAME ".UF2"
#define AUTO_BAD        "/DPI/UPDATE/" DPI_BOARD_NAME ".BAD"
#define AUTO_OLD        "/DPI/UPDATE/" DPI_BOARD_NAME ".OLD"   // done: nothing writes it back (Martin 2026-12-04)
#define AUTO_MARK       "/DPI/UPDATE/AUTO.TXT"  // the CRC of the file last written: did its firmware start?

typedef struct {
    uint32_t magic0, magic1, flags, addr, size, block, nblocks, family;
    uint8_t data[476];
    uint32_t magic_end;
} uf2_t;

enum { S_IDLE, S_CHECK, S_ERASE, S_WRITE, S_LAST, S_REBOOT, S_DONE, S_ERROR };
static int st = S_IDLE;
static FIL f;
static bool is_open;
static uf2_t blk;
static char path_[96], text[112], board_seen[16], version_seen[16];
static int target;                      // the partition written: 0 A, 1 B
static uint32_t part_start, part_size, image_end, def_page, erased, n_ours, n_written;
static bool have_mark, have_def;
static uint8_t window[48 + PAGE];       // the end of the previous page + this one: a mark across two pages
static size_t window_n;
static uint8_t def_buf[PAGE];           // the page of the IMAGE_DEF, written last with the TBYB flag
static uint32_t t0;
static bool hold;                       // SAPI held for the whole update, reset afterwards (DRAM, memory window)
static const char *hold_why;
static bool reset_due;                  // a held update failed: SAPI is to be reset (fwupdate_take_reset)
static bool held;                       // SAPI is held now (flashop_hold_sapi)
static uint8_t busy_tries;              // tries of one operation that did not run (again())
static uint8_t page[PAGE];             // the data must be in RAM for the flash: blk is, but copied for clarity
static uint32_t page_off;
static bool page_pending;               // page waits to be written (its try did not run: again())
static bool autom;                      // the automatic update from AUTO_PATH at the start
static bool differ;                     // the file is not the running firmware (automatic: compared while checked)
static uint32_t crc_file;               // CRC32 of the pages of the firmware in the file

const char *fwupdate_mark(void) {
    return fwupdate_mark_text;
}

static void close_file(void) {
    if (is_open) f_close(&f);
    is_open = false;
}

// AUTO_MARK: the firmware of AUTO_PATH was written and has not been seen running yet ("tried"): the CRC of its
// firmware pages and their length, the size and time of the file. The next start knows from it without reading the
// whole file (2 MB, ~2 s) whether the new firmware runs (its file becomes .OLD) or the bootrom went back (.BAD).
typedef struct {
    bool valid, tried;
    uint32_t crc, len, fsize, fdt;
} mark_t;

static uint32_t field(const char *b, const char *key) {
    const char *p = strstr(b, key);
    return p ? (uint32_t)strtoul(p + strlen(key), NULL, 16) : 0u;
}

static mark_t read_mark(void) {
    mark_t k = {0};
    FIL m;
    char b[96] = "";
    UINT n = 0;
    if (f_open(&m, AUTO_MARK, FA_READ) != FR_OK) return k;
    f_read(&m, b, sizeof(b) - 1, &n);
    f_close(&m);
    b[n] = 0;
    k.crc = field(b, "crc=");
    k.len = field(b, "len=");
    k.fsize = field(b, "size=");
    k.fdt = field(b, "fdt=");
    k.tried = strstr(b, "tried") != NULL;
    k.valid = k.len != 0;
    return k;
}

// the mark for the file as it is now on the SD card: its firmware is written, not yet seen running
static bool write_mark(uint32_t crc, uint32_t len) {
    FILINFO fi;
    if (f_stat(AUTO_PATH, &fi) != FR_OK) return false;
    FIL m;
    char b[96];
    UINT n = 0;
    if (f_open(&m, AUTO_MARK, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    snprintf(b, sizeof(b), "crc=%08lX len=%08lX size=%08lX fdt=%08lX tried", (unsigned long)crc, (unsigned long)len,
             (unsigned long)fi.fsize, (unsigned long)((uint32_t)fi.fdate << 16 | fi.ftime));
    FRESULT w = f_write(&m, b, (UINT)strlen(b), &n);
    return f_close(&m) == FR_OK && w == FR_OK && n == strlen(b);
}

// the file for the start is broken or its firmware did not start: out of the way, once
static void auto_bad(void) {
    f_unlink(AUTO_BAD);
    f_rename(AUTO_PATH, AUTO_BAD);
    f_unlink(AUTO_MARK);
}

// Its firmware runs (written now, or the same already): the file becomes .OLD (Martin 2026-12-04), so that nothing
// writes it back later; a firmware loaded by cable or BOOTSEL stays.
static void auto_done(const char *why) {
    f_unlink(AUTO_OLD);
    f_rename(AUTO_PATH, AUTO_OLD);
    f_unlink(AUTO_MARK);
    config_log("firmware: %s: %s renamed to %s", why, AUTO_PATH, AUTO_OLD);
}

static bool boot_mode;                  // fwupdate_boot: before the cards and core 1 run, nothing else in between
static bool boot_held;                  // fwupdate_boot held RDY itself (a restart of the DPI, not the start gate)

static void fail(const char *why) {
    close_file();
    if (held) {                         // it stood for nothing: its DRAM or its map is not to be trusted any more
        flashop_hold_sapi(false);
        held = false;
        reset_due = true;
    }
    if (boot_held) {
        dpi_bus_hold_wait(false);
        boot_held = false;
        reset_due = true;
    }
    if (autom && st == S_CHECK) auto_bad();     // not tried again at every start
    st = S_ERROR;
    snprintf(text, sizeof(text), "error: %s", why);
    config_log("firmware update %s: %s", path_, why);
}

// the next UF2 block: 1 ours (rp2350-arm-s), 0 another one (skipped), -1 the end, -2 bad
static int next_block(void) {
    UINT n = 0;
    if (f_read(&f, &blk, sizeof(blk), &n) != FR_OK) return -2;
    if (n == 0) return -1;
    if (n != sizeof(blk) || blk.magic0 != UF2_MAGIC0 || blk.magic1 != UF2_MAGIC1 || blk.magic_end != UF2_MAGIC_END) {
        return -2;
    }
    if ((blk.flags & UF2_FLAG_NOT_MAIN) || !(blk.flags & UF2_FLAG_FAMILY) || blk.family != FAMILY_ARM_S) return 0;
    return 1;
}

// the offset of an IMAGE_DEF (block marker, then an IMAGE_TYPE item of an executable) in a page, or -1
static int find_def(const uint8_t *p) {
    for (int i = 0; i + 8 <= (int)PAGE; i += 4) {
        uint32_t w;
        memcpy(&w, p + i, 4);
        if (w == PICOBIN_BLOCK_MARKER_START && p[i + 4] == PICOBIN_BLOCK_ITEM_1BS_IMAGE_TYPE &&
            ((p[i + 6] | p[i + 7] << 8) & PICOBIN_IMAGE_TYPE_IMAGE_TYPE_BITS) == PICOBIN_IMAGE_TYPE_IMAGE_TYPE_EXE) {
            return i;
        }
    }
    return -1;
}

// the mark of the board in the image: MARK_PREFIX, then "board;version;"
static void find_mark(const uint8_t *p) {
    memcpy(window + window_n, p, PAGE);
    size_t n = window_n + PAGE, plen = strlen(MARK_PREFIX);
    for (size_t i = 0; !have_mark && i + plen < n; i++) {
        if (memcmp(window + i, MARK_PREFIX, plen)) continue;
        const char *s = (const char *)window + i + plen;
        size_t left = n - i - plen, k = 0, j;
        while (k < left && k < sizeof(board_seen) - 1 && s[k] != ';' && s[k] >= ' ') k++;
        if (k == 0 || k >= left || s[k] != ';') continue;     // the search text itself, or cut off: the next page
        for (j = k + 1; j < left && j - k - 1 < sizeof(version_seen) - 1 && s[j] != ';' && s[j] >= ' '; j++) {}
        if (j >= left || s[j] != ';') continue;
        memcpy(board_seen, s, k);
        board_seen[k] = 0;
        memcpy(version_seen, s + k + 1, j - k - 1);
        version_seen[j - k - 1] = 0;
        have_mark = true;
    }
    size_t keep = n < 48 ? n : 48;      // the end of this page for the next one
    memmove(window, window + n - keep, keep);
    window_n = keep;
}

static bool start(const char *path, bool hold_sapi, bool automatic, const char **err) {
    const flashop_layout_t *l = flashop_layout();
    const char *e = NULL;
    if (st == S_CHECK || st == S_ERASE || st == S_WRITE || st == S_LAST || st == S_REBOOT) e = "an update runs";
    else if (!l->count) e = "the flash has no partitions: load the firmware once by cable (tools/probe_load.py --pt)";
    else if (l->boot != 0 && l->boot != 1) e = "the firmware runs from neither A nor B";
    else if (usb_disk_state() == USB_DISK_PC) e = "the SD card is on the PC: 'sd sapi' first";
    // the running firmware is on trial (not bought yet): the other partition holds the only firmware that is
    else if (flashop_buy_pending() || ((l->tbyb & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING) && !flashop_bought()))
        e = "this firmware is new and not confirmed yet: try again in a few seconds";
    if (!e) {
        snprintf(path_, sizeof(path_), "%s", path);
        if (f_open(&f, path_, FA_READ) != FR_OK) e = "no such file";
    }
    if (e) {
        if (err) *err = e;
        return false;
    }
    is_open = true;
    target = l->boot ^ 1;
    part_start = l->first[target];
    part_size = l->end[target] - l->first[target];
    image_end = erased = n_ours = n_written = 0;
    busy_tries = 0;
    page_pending = false;
    def_page = UINT32_MAX;
    have_mark = have_def = false;
    window_n = 0;
    board_seen[0] = version_seen[0] = 0;
    // SAPI stands for the whole update and is reset afterwards (Martin 2026-12-04: anyone counts on that): its DRAM
    // would not be refreshed while the Z80 stands for an operation, and the memory window / RAM-1V of the DPI-1 must
    // not be left by core 1 while the Z80 could go on (flashop.c)
    hold_why = automatic ? "the update at the start" : hold_sapi ? "asked" : dpi_config.dram ? "DRAM in the rack" : NULL;
#if defined(DPI_BOARD_DPI1)
    if (!hold_why && dpi1_win_active()) hold_why = "the memory window or the RAM-1V mapped";
#endif
    hold = hold_why != NULL;
    held = false;
    autom = automatic;
    differ = false;
    crc_file = 0;
    t0 = time_us_32();
    st = S_CHECK;
    snprintf(text, sizeof(text), "checking %s", path_);
    if (!autom) {                       // the automatic one checks quietly at every start, it logs when it writes
        config_log("firmware update from %s into partition %c%s%s%s", path_, 'A' + target,
                   hold ? "; SAPI stands for the update and is reset afterwards (" : "", hold ? hold_why : "",
                   hold ? ")" : "");
    }
    return true;
}

bool fwupdate_start(const char *path, bool hold_sapi, const char **err) {
    return start(path, hold_sapi, false, err);
}

static uint32_t auto_check_us;         // how long the quick check at the start took ('dpi update')
static const char *auto_result = "not checked yet";

// The automatic update at the start (fwupdate_boot). No file: nothing to do. After an update (the mark: the file has
// its size and time): the CRC of the running firmware (1 MB from the flash by DMA, ~30 ms) says whether the new one
// runs (.OLD) or the bootrom went back (.BAD). Else the whole file is checked (~2 s). Not while this firmware is on
// trial (not bought): the one that stays decides.
static void auto_check(void) {
    FILINFO fi;
    const flashop_layout_t *lay = flashop_layout();
    if (!lay->count || usb_disk_state() == USB_DISK_PC) return;
    if (lay->tbyb & BOOT_TBYB_AND_UPDATE_FLAG_BUY_PENDING) {
        auto_result = "this firmware is on trial (not bought yet): not checked";
        return;
    }
    if (f_stat(AUTO_PATH, &fi) != FR_OK) {
        auto_result = "no file";
        return;
    }
    const flashop_layout_t *l = flashop_layout();
    mark_t m = read_mark();
    uint32_t fdt = (uint32_t)fi.fdate << 16 | fi.ftime;
    if (m.valid && m.fsize == (uint32_t)fi.fsize && m.fdt == fdt && m.len <= l->run_end - l->run_start) {
        uint32_t t = time_us_32();
        bool same = flashop_crc32((const void *)XIP_BASE, m.len) == m.crc;     // the running firmware, by DMA
        auto_check_us = time_us_32() - t;
        if (same) {                     // it runs (bought, but the DPI went off before it renamed the file)
            auto_result = "its firmware runs: renamed to .OLD (quick check)";
            auto_done("its firmware runs");
            return;
        }
        if (m.tried) {                  // written before, the file is the same, and the bootrom went back
            auto_bad();
            st = S_ERROR;
            snprintf(text, sizeof(text), "error: the firmware of %s did not start: renamed to %s", AUTO_PATH,
                     AUTO_BAD);
            config_log("firmware update at the start: %s", text + 7);
            auto_result = "its firmware did not start: renamed to .BAD";
            return;
        }
    }
    auto_result = "the file or the firmware changed: checked whole";
    start(AUTO_PATH, true, true, NULL);
}

// the whole check found the firmware of the file: is it the running one, or is it to be written?
static bool auto_decide(void) {
    uint32_t file_size = (image_end + FLASHOP_SECTOR - 1u) & ~(FLASHOP_SECTOR - 1u);
    if (!differ && file_size == flashop_image_end()) {     // this firmware is the one of the file: nothing to do
        close_file();
        auto_done("it holds the running firmware");
        auto_result = "the file holds the running firmware: renamed to .OLD";
        st = S_IDLE;
        return false;
    }
    auto_result = "the file holds another firmware: written";
    config_log("firmware update at the start: %s holds %s %s, not the running firmware: into partition %c; SAPI "
               "stands for it and is reset afterwards", AUTO_PATH, board_seen, version_seen, 'A' + target);
    return true;
}

// At the start of the DPI, before its cards, Wi-Fi and core 1 (main.c, Martin 2026-12-04: not later, when nobody
// expects SAPI to stand). Nothing changed: the quick check, tens of ms. The file holds another firmware: it is
// written here, SAPI held (after power on the start gate holds it anyway: sapi_held), then the DPI restarts into it
// and the new firmware resets SAPI (a cold start). tick: called meanwhile (the LED).
void fwupdate_boot(bool sapi_held, void (*tick)(void)) {
    boot_mode = true;
    auto_check();
    while (st == S_CHECK) {             // the whole file, only when it or the firmware changed (~2 s)
        fwupdate_poll();
        if (tick) tick();
    }
    if (st == S_ERASE) {
        if (!sapi_held) {               // a restart of the DPI: SAPI runs, hold it now (RDY from the SIO)
            dpi_bus_hold_wait(true);
            boot_held = true;
        }
        while (st == S_ERASE || st == S_WRITE || st == S_LAST) {
            if (!dpi_bus_wait_held()) dpi_bus_hold_wait(true);  // the cold start lets WAIT go after 5 s (main.c)
            fwupdate_poll();
            if (tick) tick();
        }
    }
    if (st == S_REBOOT) {
        config_log("firmware update at the start: restarting into partition %c", 'A' + target);
        board_request_cold();           // the new firmware holds SAPI until its cards run, then resets it
        rom_reboot(REBOOT2_FLAG_REBOOT_TYPE_FLASH_UPDATE | REBOOT2_FLAG_NO_RETURN_ON_SUCCESS, 10,
                   XIP_BASE + part_start, 0);
        watchdog_reboot(0, 0, 10);      // the bootrom refused: the old firmware again (the mark then says .BAD)
        while (true) tight_loop_contents();
    }
    boot_mode = false;                  // nothing to do, or it failed (fail: SAPI let go, reset_due)
}

void fwupdate_stop(void) {
    if (st == S_IDLE || st == S_DONE || st == S_ERROR || st == S_REBOOT) return;
    fail("stopped (the other partition is left unfinished: it is not booted)");
}

bool fwupdate_busy(void) {
    return st == S_CHECK || st == S_ERASE || st == S_WRITE || st == S_LAST || st == S_REBOOT;
}

const char *fwupdate_state(void) {
    if (st == S_IDLE) return "idle";
    if (st == S_CHECK) snprintf(text, sizeof(text), "checking %s: %lu pages", path_, (unsigned long)n_ours);
    if (st == S_ERASE) snprintf(text, sizeof(text), "erasing partition %c: %lu of %lu KB", 'A' + target,
                                (unsigned long)(erased / 1024u), (unsigned long)(image_end / 1024u));
    if (st == S_WRITE) snprintf(text, sizeof(text), "writing partition %c: %lu of %lu pages", 'A' + target,
                                (unsigned long)n_written, (unsigned long)n_ours);
    if ((st == S_ERASE || st == S_WRITE) && hold) {
        size_t n = strlen(text);
        snprintf(text + n, sizeof(text) - n, " (SAPI held)");
    }
    return text;
}

uint32_t fwupdate_reboot_base(void) {
    return st == S_REBOOT ? XIP_BASE + part_start : 0u;
}

static void check_pass(void) {
    for (int k = 0; k < CHECK_BLOCKS; k++) {
        int r = next_block();
        if (r == -2) { fail("not a UF2 file, or it ends inside a block"); return; }
        if (r == 0) continue;
        if (r == -1) {                  // the whole file seen
            const char *e = NULL;
            if (!n_ours) e = "no block of the RP2350 (rp2350-arm-s) in the file";
            else if (!have_def) e = "no IMAGE_DEF in the first 4 KB: not a firmware for the flash";
            else if (!have_mark) e = "no mark of the board in the image: a firmware from before the network update?";
            else if (strcmp(board_seen, DPI_BOARD_NAME)) e = "a firmware for another board";
            if (e) { fail(e); return; }
            if (autom && !auto_decide()) return;
            config_log("firmware update: %s %s, %lu KB checked, erasing partition %c", board_seen, version_seen,
                       (unsigned long)(image_end / 1024u), 'A' + target);
            st = S_ERASE;
            return;
        }
        if (blk.size != PAGE || blk.addr % PAGE || blk.addr < XIP_BASE || blk.addr - XIP_BASE + PAGE > part_size) {
            { fail("a block outside the partition (or not 256 B)"); return; }
        }
        uint32_t off = blk.addr - XIP_BASE;
        n_ours++;
        if (off + PAGE > image_end) image_end = off + PAGE;
        crc_file = web_crc32(crc_file, blk.data, PAGE);
        const flashop_layout_t *l = flashop_layout();
        if (!differ && (off + PAGE > l->run_end - l->run_start ||
                        memcmp(flashop_phys(l->run_start + off), blk.data, PAGE))) {
            differ = true;              // (after a buy the running IMAGE_DEF has its TBYB flag clear again)
        }
        if (!have_def && off < FLASHOP_SECTOR && find_def(blk.data) >= 0) {
            have_def = true;
            def_page = off;
        }
        find_mark(blk.data);
    }
}

// An operation that did not run because core 1 waits for core 0 (a block of a RAM disk, code review 2026-12-04):
// the same one on the next pass, when the main loop has served it; true = try again
static bool again(const char *e) {
    return e == flashop_err_core1 && ++busy_tries <= 50;
}

static void erase_pass(void) {
    if (hold && !held) {                // SAPI stands from the first flash operation on
        flashop_hold_sapi(true);
        held = true;
    }
    uint32_t need = (image_end + FLASHOP_SECTOR - 1u) & ~(FLASHOP_SECTOR - 1u);
    if (erased >= need) {
        if (f_lseek(&f, 0) != FR_OK) { fail("cannot read the file again"); return; }
        st = S_WRITE;
        return;
    }
    const char *e = NULL;
    if (!flashop_erase(part_start + erased, FLASHOP_SECTOR, &e)) {
        if (!again(e)) fail(e);
        return;
    }
    busy_tries = 0;
    erased += FLASHOP_SECTOR;
}

static bool write_page(uint32_t off, const uint8_t *data, const char **e) {
    if (!flashop_program(part_start + off, data, PAGE, e)) return false;
    if (memcmp(flashop_phys(part_start + off), data, PAGE)) {
        *e = "a page reads back wrong";
        return false;
    }
    return true;
}


// false: not written now (try again on the next pass, or the update failed)
static bool write_pending(void) {
    const char *e = NULL;
    if (!write_page(page_off, page, &e)) {
        if (!again(e)) fail(e);
        return false;
    }
    busy_tries = 0;
    page_pending = false;
    n_written++;
    return true;
}

static void write_pass(void) {
    if (page_pending && !write_pending()) return;
    for (int k = 0; k < WRITE_PAGES; k++) {
        int r = next_block();
        if (r == -2) { fail("the file changed while it was written"); return; }
        if (r == 0) continue;
        if (r == -1) {
            st = S_LAST;
            return;
        }
        uint32_t off = blk.addr - XIP_BASE;
        if (off == def_page) {          // later, with the TBYB flag
            memcpy(def_buf, blk.data, PAGE);
            n_written++;
            continue;
        }
        memcpy(page, blk.data, PAGE);
        page_off = off;
        page_pending = true;
        if (!write_pending()) return;
    }
}

static void last_pass(void) {
    int i = find_def(def_buf);
    if (i < 0) { fail("the IMAGE_DEF is gone"); return; }
    def_buf[i + 7] |= (uint8_t)(PICOBIN_IMAGE_TYPE_EXE_TBYB_BITS >> 8);   // try before you buy
    const char *e = NULL;
    if (!write_page(def_page, def_buf, &e)) {
        if (!again(e)) fail(e);
        return;
    }
    close_file();
    if (strcasecmp(path_, AUTO_PATH)) { // as the file for the start until the new firmware runs (then .OLD), and an
        f_unlink(AUTO_PATH);            // older one waiting there must not come back
        if (f_rename(path_, AUTO_PATH) == FR_OK) config_log("firmware update: %s kept as %s until its firmware runs",
                                                            path_, AUTO_PATH);
    }
    // the next start sees whether this firmware runs (or the bootrom went back); without the mark a firmware that
    // does not start would be written again at every start (code review 2026-12-04)
    if (!write_mark(crc_file, image_end)) {
        auto_bad();
        fail("/DPI/UPDATE/AUTO.TXT can not be written (the SD card full?): the file renamed to .BAD");
        return;
    }
    if (hold) board_request_cold();     // the new firmware holds SAPI until the cards run, then resets it
    st = S_REBOOT;
    snprintf(text, sizeof(text), "done: %s %s written into partition %c in %lu s, restarting into it", board_seen,
             version_seen, 'A' + target, (unsigned long)((time_us_32() - t0) / 1000000u));
    config_log("firmware update: %s", text + 6);
}

void fwupdate_poll(void) {
    static bool confirmed;
    if (!confirmed && flashop_bought()) {   // a new firmware bought itself: the file it came from is done
        confirmed = true;
        mark_t m = read_mark();
        if (m.valid && m.tried) {
            auto_done("the new firmware runs");
            auto_result = "its firmware runs (bought after the update): renamed to .OLD";
        }
    }
    if (st == S_CHECK) check_pass();
    else if (st == S_ERASE) erase_pass();
    else if (st == S_WRITE) write_pass();
    else if (st == S_LAST) last_pass();
}

bool fwupdate_take_reset(void) {
    bool r = reset_due;
    reset_due = false;
    return r;
}

bool fwupdate_holds_sapi(void) {
    return hold && fwupdate_busy();
}

const char *fwupdate_auto_path(void) {
    return AUTO_PATH;
}

const char *fwupdate_auto_result(uint32_t *quick_us) {
    if (quick_us) *quick_us = auto_check_us;
    return auto_result;
}
