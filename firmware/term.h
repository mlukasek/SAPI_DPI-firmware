// The DPI's own terminal on an emulated serial line (2026-10-21, docs/funkce/terminal.md): the web page (Terminal,
// /api/v1/term) and the MCP tool cpm, both on the tap of serline.h. Core 0, main loop.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "serline.h"

// The line: "" = the one the terminal is on, else the first ('lines' order); a number from 1; or a part of its name
// ("10h", "line B", "DSP-1"). NULL: no such line.
serline_t *term_line(const char *which);

// Keys typed as UTF-8 (the web page, MCP) into SAPI as KOI-8cs2; how many characters were taken (the queue holds
// 128 bytes; the rest the caller sends again later).
size_t term_type(const char *utf8, size_t n);

// What the card sent from *from on, as a JSON string with its quotes (UTF-8, control characters as \u00XX for the
// terminal of the page); *from moves past what fitted. lost: older bytes were gone already.
size_t term_json(uint32_t *from, bool *lost, char *out, size_t size);

// The same as plain text for a reader without a terminal (MCP): CR left out, LF a new line, BS takes the last
// character back, other control characters left out.
size_t term_plain(uint32_t *from, bool *lost, char *out, size_t size);

// The last bytes the card sent end with a CP/M prompt ("A>" .. "P>" after a new line).
bool term_at_prompt(void);
