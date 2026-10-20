// The light debugger (2026-10-20, docs/plan.md point 7, stage 1; DPI-1 only): the program of SAPI stopped by NMI
// into a handler in borrowed RAM (tests/z80/dbgstub.asm at 0066h-00D1h; what was there is kept and put back on
// 'go'), its registers shown and changed, then it goes on with RETN. No PIO: bus master and NMI only.
// Console 'debug [stop|go|set <reg> <hex>]', web GET /api/v1/debug, MCP tool 'debug'.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

bool debug_stopped(void);
const char *debug_stop(void);                       // NULL or why not
const char *debug_go(void);
const char *debug_set(const char *reg, uint32_t value);
void debug_print(void);                             // console
size_t debug_json(char *buf, size_t size);          // web

// The borrowed bytes while the program is stopped: reads of them show what the program had there, writes go there
// (memweb.c, so that the web and 'bus dump' see the memory of the program, not the handler)
void debug_overlay(uint16_t addr, uint8_t *d, uint32_t n);
void debug_write_through(uint16_t addr, const uint8_t *d, uint32_t n);
bool debug_borrowed(uint16_t addr, uint32_t n);     // the range touches the borrowed bytes
