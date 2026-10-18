// Repository API (Unicard-compatible interface, docs/unicard.md) on two Z80 ports:
//   base     OUT command, IN status (4 bytes, then 00)
//   base + 1 OUT parameter/data byte, IN output/data byte
// Step 13c: the protocol core without the SD card: status, phases, parameters, RESET, ASCII, STSR, STORNO, REV,
// REVD, BOOT, INTCALLER, RTC (60h-63h, AON timer), INFO. Error codes in status byte 2 as MZPico.
//
// The port handlers run on core 1 (devio). The console on core 0 can drive the same core through repo_in/repo_out
// (a spin lock keeps them apart).

#pragma once

#include <stdint.h>
#include <stdbool.h>
#include "board.h"                // DPI_BOARD_NAME, DPI_BOARD_REVD

// also in firmware/CMakeLists.txt (DPI_VERSION); REVD carries only MAJOR and MINOR (4 bytes, the format of Unicard)
#define DPI_VERSION_MAJOR 0
#define DPI_VERSION_MINOR 3
#define DPI_VERSION_PATCH 0
#define DPI_STR_(x) #x
#define DPI_STR(x) DPI_STR_(x)
#define DPI_VERSION_TEXT DPI_STR(DPI_VERSION_MAJOR) "." DPI_STR(DPI_VERSION_MINOR) "." DPI_STR(DPI_VERSION_PATCH)

#define REPO_PORT_DEFAULT 0xB0

// error codes in status byte 2 (as MZPico)
#define REPO_ERR_NOT_IMPLEMENTED 1
#define REPO_ERR_BAD_PARAM       2
#define REPO_ERR_OVERFLOW        3
#define REPO_ERR_NO_FILE         4
#define REPO_ERR_BUSY            5
#define REPO_ERR_FATFS           6
#define REPO_ERR_CLOUD           7

// status byte 0
#define REPO_ST_PARAMRQ     0x01    // waiting for parameter bytes
#define REPO_ST_DOUTRQ      0x02    // output ready on the data port
#define REPO_ST_DIR         0x04
#define REPO_ST_FILE_READ   0x08
#define REPO_ST_FILE_WRITE  0x10
#define REPO_ST_EOF         0x20
#define REPO_ST_IN_PROGRESS 0x40
#define REPO_ST_ERROR       0x80

// Map the two ports with devio (devio_init must have been called). Starts the AON clock at 1.1.1980 if it is not
// running yet.
void repo_init(uint8_t base_port);

// One Z80 access: offset 0 = command/status port, 1 = data port. For the console (core 0) and for tests.
uint8_t repo_in(uint8_t offset);
void repo_out(uint8_t offset, uint8_t value);

// Diagnostics: busy, last request, write queue head and tail
void repo_debug(uint32_t out[4]);

// BOOT (07h) asks for a reset of SAPI. Core 0 polls this (true once per request) and pulls /RTL.
bool repo_take_boot_request(void);
