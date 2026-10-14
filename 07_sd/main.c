// DPI firmware, step 7: microSD card over SPI1 with the FatFs file system
//
// What to try here:
//  - an external library as a git submodule (lib/no-OS-FatFS, by Carl Kugler) and how CMake pulls it in
//  - hw_config.c: the library asks the application for its hardware (which SPI, which pins)
//  - FatFs: f_mount, f_opendir/f_readdir, f_open/f_write/f_read, f_getfree
//  - the card on DPI-1L has its CS tied to GND: the test shows whether the card accepts that
// The bus pins stay passive inputs in this step; the card does not touch the SAPI bus.
//
// Commands (type into the terminal, finish with Enter):
//   help          list of commands
//   sd            initialise the card, print its identity and size, mount the file system
//   ls [dir]      list a directory (default the root)
//   sdtest [kb]   write a test file DPI_TEST.BIN (default 256 KB), read it back, compare, print speed
//   cat <file>    print the beginning of a text file
//   pins          print all bus signals once

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "pico/stdlib.h"
#include "pico/cyw43_arch.h"
#include "ff.h"
#include "f_util.h"
#include "hw_config.h"
#include "sd_card.h"
#include "dpi_bus.h"

#define LINE_MAX 64

static bool mounted;

static void print_help(void) {
    printf("\nDPI step 7: microSD (SPI1, FatFs)\n");
    printf("  help         this text\n");
    printf("  sd           init the card, identity and size, mount\n");
    printf("  ls [dir]     list a directory\n");
    printf("  sdtest [kb]  write DPI_TEST.BIN (default 256 KB), read back, compare, speed\n");
    printf("  cat <file>   print the beginning of a text file\n");
    printf("  pins         print all bus signals once\n");
}

static const char *card_type_name(card_type_t t) {
    switch (t) {
        case SDCARD_V1:   return "SD v1 (standard capacity)";
        case SDCARD_V2:   return "SD v2 (standard capacity)";
        case SDCARD_V2HC: return "SDHC/SDXC (high capacity)";
        case SDCARD_NONE: return "none";
        default:          return "unknown";
    }
}

static bool cmd_sd(void) {
    // sd_init_driver() first: it sets up SPI and fills the function pointers of the card object
    // (card->init, read_blocks, ...). Calling card->init before it jumped to address 0 -> HardFault, lockup.
    if (!sd_init_driver()) {
        printf("sd_init_driver failed\n");
        return false;
    }
    sd_card_t *card = sd_get_by_num(0);
    // the card's own init: 400 kHz, CMD0 (go to SPI mode), CMD8, ACMD41, read CSD and CID, then full speed
    absolute_time_t t0 = get_absolute_time();
    DSTATUS st = card->init(card);
    int64_t init_us = absolute_time_diff_us(t0, get_absolute_time());
    if (st & STA_NOINIT) {
        printf("card init failed (DSTATUS %02X) - no card, or it does not like CS tied to GND?\n", st);
        return false;
    }
    const uint8_t *cid = card->state.CID;       // Card IDentification register, 16 bytes
    uint64_t bytes = (uint64_t)card->get_num_sectors(card) * 512u;
    printf("card init OK in %lld ms: %s\n", init_us / 1000, card_type_name(card->state.card_type));
    printf("  manufacturer %02X, OEM '%c%c', product '%c%c%c%c%c', rev %u.%u, serial %02X%02X%02X%02X, date %u/%02u\n",
           cid[0], cid[1], cid[2], cid[3], cid[4], cid[5], cid[6], cid[7], cid[8] >> 4, cid[8] & 15,
           cid[9], cid[10], cid[11], cid[12],
           2000u + (((cid[13] & 0x0F) << 4) | (cid[14] >> 4)), cid[14] & 0x0F);
    printf("  size %llu MB (%lu sectors of 512 B)\n", bytes / 1000000u, (unsigned long)(bytes / 512u));

    FRESULT fr = f_mount(&card->state.fatfs, "0:", 1);
    if (fr != FR_OK) {
        printf("f_mount: %s (%d)\n", FRESULT_str(fr), fr);
        return false;
    }
    mounted = true;
    const char *fs_names[] = {"?", "FAT12", "FAT16", "FAT32", "exFAT"};
    FATFS *fs;
    DWORD free_clusters;
    if (f_getfree("0:", &free_clusters, &fs) == FR_OK) {
        uint64_t total = (uint64_t)(fs->n_fatent - 2) * fs->csize * 512u;
        uint64_t free = (uint64_t)free_clusters * fs->csize * 512u;
        printf("  file system %s, cluster %u B, %llu MB total, %llu MB free\n",
               fs_names[fs->fs_type <= 4 ? fs->fs_type : 0], fs->csize * 512u,
               total / 1000000u, free / 1000000u);
    }
    return true;
}

static bool ensure_mounted(void) {
    return mounted || cmd_sd();
}

static void cmd_ls(const char *path) {
    if (!ensure_mounted()) {
        return;
    }
    DIR dir;
    FILINFO fi;
    FRESULT fr = f_opendir(&dir, path ? path : "0:/");
    if (fr != FR_OK) {
        printf("f_opendir: %s (%d)\n", FRESULT_str(fr), fr);
        return;
    }
    while (f_readdir(&dir, &fi) == FR_OK && fi.fname[0]) {
        if (fi.fattrib & AM_DIR) {
            printf("  %-40s  <DIR>\n", fi.fname);
        } else {
            printf("  %-40s  %10lu\n", fi.fname, (unsigned long)fi.fsize);
        }
    }
    f_closedir(&dir);
}

// Write a file with a known pattern in 4 KB blocks, read it back and compare; time both.
static void cmd_sdtest(uint32_t kb) {
    static uint8_t buf[4096];
    if (!ensure_mounted()) {
        return;
    }
    if (kb == 0) {
        kb = 256;
    }
    const uint32_t blocks = kb / 4;
    FIL f;
    FRESULT fr = f_open(&f, "0:/DPI_TEST.BIN", FA_CREATE_ALWAYS | FA_WRITE);
    if (fr != FR_OK) {
        printf("f_open for writing: %s (%d)\n", FRESULT_str(fr), fr);
        return;
    }
    absolute_time_t t0 = get_absolute_time();
    for (uint32_t b = 0; b < blocks; b++) {
        for (uint32_t i = 0; i < sizeof(buf); i++) {
            buf[i] = (uint8_t)(b * 7 + i * 13);        // a pattern that differs in every block
        }
        UINT written;
        fr = f_write(&f, buf, sizeof(buf), &written);
        if (fr != FR_OK || written != sizeof(buf)) {
            printf("f_write block %lu: %s (%d)\n", (unsigned long)b, FRESULT_str(fr), fr);
            f_close(&f);
            return;
        }
    }
    f_close(&f);
    int64_t wus = absolute_time_diff_us(t0, get_absolute_time());

    fr = f_open(&f, "0:/DPI_TEST.BIN", FA_READ);
    if (fr != FR_OK) {
        printf("f_open for reading: %s (%d)\n", FRESULT_str(fr), fr);
        return;
    }
    uint32_t errors = 0;
    t0 = get_absolute_time();
    for (uint32_t b = 0; b < blocks; b++) {
        UINT got;
        fr = f_read(&f, buf, sizeof(buf), &got);
        if (fr != FR_OK || got != sizeof(buf)) {
            printf("f_read block %lu: %s (%d)\n", (unsigned long)b, FRESULT_str(fr), fr);
            break;
        }
        for (uint32_t i = 0; i < sizeof(buf); i++) {
            if (buf[i] != (uint8_t)(b * 7 + i * 13)) {
                errors++;
            }
        }
    }
    f_close(&f);
    int64_t rus = absolute_time_diff_us(t0, get_absolute_time());

    printf("DPI_TEST.BIN %lu KB: write %lld ms (%lu KB/s), read %lld ms (%lu KB/s), %lu byte error(s)\n",
           (unsigned long)kb, wus / 1000, (unsigned long)(kb * 1000000ull / (uint64_t)(wus ? wus : 1)),
           rus / 1000, (unsigned long)(kb * 1000000ull / (uint64_t)(rus ? rus : 1)), (unsigned long)errors);
    printf("sdtest %s\n", errors == 0 ? "PASSED" : "FAILED");
}

static void cmd_cat(const char *name) {
    if (!name) {
        printf("usage: cat <file>\n");
        return;
    }
    if (!ensure_mounted()) {
        return;
    }
    FIL f;
    FRESULT fr = f_open(&f, name, FA_READ);
    if (fr != FR_OK) {
        printf("f_open: %s (%d)\n", FRESULT_str(fr), fr);
        return;
    }
    char buf[1025];
    UINT got;
    if (f_read(&f, buf, sizeof(buf) - 1, &got) == FR_OK) {
        buf[got] = '\0';
        printf("%s\n", buf);
    }
    f_close(&f);
}

static void execute(char *line) {
    char *cmd = strtok(line, " ");
    char *arg1 = strtok(NULL, " ");

    if (cmd == NULL) {
        return;
    } else if (strcmp(cmd, "help") == 0) {
        print_help();
    } else if (strcmp(cmd, "sd") == 0) {
        cmd_sd();
    } else if (strcmp(cmd, "ls") == 0) {
        cmd_ls(arg1);
    } else if (strcmp(cmd, "sdtest") == 0) {
        cmd_sdtest(arg1 ? (uint32_t)strtoul(arg1, NULL, 0) : 0);
    } else if (strcmp(cmd, "cat") == 0) {
        cmd_cat(arg1);
    } else if (strcmp(cmd, "pins") == 0) {
        dpi_bus_print(dpi_bus_read());
    } else {
        printf("unknown command '%s', try help\n", cmd);
    }
}

int main(void) {
    // Bus pins first: until now they are in the reset state (isolated, pull-down on).
    dpi_bus_init_passive();

    stdio_init_all();
    if (cyw43_arch_init() != 0) {
        printf("cyw43_arch_init failed, no LED\n");
    }

    char line[LINE_MAX];
    size_t len = 0;
    int last_c = 0;
    bool was_connected = false;
    bool led = false;
    absolute_time_t next_blink = get_absolute_time();

    while (true) {
        // a terminal has just been opened -> greet it
        bool connected = stdio_usb_connected();
        if (connected && !was_connected) {
            print_help();
            printf("> ");
        }
        was_connected = connected;

        // heartbeat LED, without sleep_ms() so the console stays responsive
        if (time_reached(next_blink)) {
            led = !led;
            cyw43_arch_gpio_put(CYW43_WL_GPIO_LED_PIN, led);
            next_blink = delayed_by_ms(next_blink, 500);
        }

        // console: collect characters into 'line' until Enter
        int c = getchar_timeout_us(0);
        if (c == PICO_ERROR_TIMEOUT) {
            continue;
        }
        bool lf_after_cr = (c == '\n' && last_c == '\r');  // terminal sends CR LF: one Enter, not two
        last_c = c;
        if (lf_after_cr) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            printf("\n");
            line[len] = '\0';
            execute(line);
            len = 0;
            printf("> ");
        } else if ((c == '\b' || c == 0x7F) && len > 0) {
            len--;
            printf("\b \b");                // erase the character in the terminal
        } else if (c >= ' ' && c < 0x7F && len < LINE_MAX - 1) {
            line[len++] = (char)c;
            putchar(c);                     // echo
        }
    }
}
