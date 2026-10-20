// The memory of SAPI on the web and in the console (2026-10-20, docs/plan.md point 7; DPI-1 only, as bus master
// through sapimem.h). The Z80 runs on between the pieces (512 B, or 1 KB with MAP switched), so a range read while
// a program runs is not one moment of the memory.
//
//   GET /api/v1/mem?addr=C000&len=256[&map=C0]               JSON for the hex viewer (at most 4 KB):
//                                                            {"addr":"C000","len":256,"map":"C0","hex":"00FF..."}
//   GET /api/v1/mem?addr=0&len=65536&format=bin|hex[&map=]  a download, raw or Intel HEX (16-bit addresses)
//   PUT /api/v1/mem?addr=0100&format=bin|hex[&map=]         an upload: raw from addr, or Intel HEX at its own
//                                                            addresses (addr not used); every piece read back.
//                                                            The answer: bytes, from, to, start (record 03/05), crc
//
// map: bits 7-6 of port 63h (MAP2, MAP1) set for the time of each piece (sapimem_mapped), e.g. C0 for the CGA-1V
// at C000h; without it the memory as the Z80 has it now. F800h-FFFFh (AND-1V) gets the slow strobe either way.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "web.h"

// n bytes from addr; map < 0: as the Z80 has it now, else 63h bits 7-6 = map for each piece. NULL or why not.
const char *memweb_read(int map, uint16_t addr, uint8_t *d, uint32_t n);

// web: 0 = set up in r, else the HTTP status (msg: why)
int memweb_get(const web_req_t *q, web_resp_t *r, char *buf, size_t size, const char **msg);
int memweb_put(const web_req_t *q, web_resp_t *r, const char **msg);
