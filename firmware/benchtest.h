// bench test: a destructive test of the physical cards of DPI.INI [bench] by bus master (2026-10-20, DPI-1 only;
// firmware/benchtest.c, docs/funkce/benchtest.md). The Z80 is sent into DI; HALT by NMI, the memory of SAPI is
// overwritten, ZRMD-1 is saved to the SD card and loaded back, SAPI is reset at the end.
// Console: bench test [card|all], bench yes / bench no (the questions), bench stop; the web and MCP the same.

#pragma once

#include <stdbool.h>

const char *benchtest_start(const char *which);     // NULL = asks for the go-ahead now, else why not
void benchtest_answer(bool yes);
void benchtest_stop(void);
void benchtest_poll(void);                          // main loop: the next piece
bool benchtest_running(void);
void benchtest_print(void);                         // the block "bench test": the question, then a line per card
