// KOI-8cs2, the Czech character set of SAPI-1 (C0h-FFh; AND-1V, AND-1Z, DBS-1A, printers), for file names of the
// Repository API (docs/unicard.md 8a). FatFs keeps names in UTF-8 (FF_LFN_UNICODE 2).

#pragma once

#include <stdint.h>
#include <stddef.h>

// KOI-8cs2 bytes (ended by 00) -> UTF-8. Bytes 80h-BFh (semigraphics) and undefined positions become '_'.
// Returns the length written (always ended by 00, cut at size - 1).
size_t koi8_to_utf8(const uint8_t *in, char *out, size_t size);

// UTF-8 -> KOI-8cs2 bytes (ended by 00). Characters that KOI-8cs2 does not have: a sensible ASCII form (u for u with
// a mark that KOI-8cs2 lacks, ss for sharp s, ' for typographic quotes, - for dashes), otherwise '_'.
size_t utf8_to_koi8(const char *in, uint8_t *out, size_t size);

// Case-insensitive comparison of two KOI-8cs2 names of n bytes at most (ASCII and the Czech letters C0h-DFh / E0h-FFh).
int koi8_ncasecmp(const uint8_t *a, const uint8_t *b, size_t n);

// The same without the diacritics: a KOI-8cs2 letter counts as its ASCII base letter in upper case (z with caron = Z,
// a with acute = A). CP/M gives programs only 7-bit command lines (BDOS AND 7FH), so ZABA.TXT must find zaba with marks.
uint8_t koi8_plain(uint8_t c);
int koi8_nplaincmp(const uint8_t *a, const uint8_t *b, size_t n);
