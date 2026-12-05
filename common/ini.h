// INI files on the SD card (core 0, FatFs): "[section]", "key = value", ';' or '#' comments, values may be quoted.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "ff.h"

// Reads key from section into out (cut to size - 1). false if the file, section or key is missing.
// The line buffer is wiped afterwards: the value may be a password.
bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size);

// Cuts an inline comment (" ; ..." or " # ...", ';'/'#' after a space or at the start) and trailing spaces.
void ini_strip_comment(char *value);

// The n-th key of section (from 0) with its value (inline comment cut). false: no more keys (or no file).
// Section names are compared without case here (GETCONFIG, step 15).
bool ini_nth(const char *path, const char *section, unsigned n, char *key, size_t ksize, char *val, size_t vsize);

// Every key of section in one pass (the section name without case): cb(key, value, ctx), the value as ini_get gives
// it (blanks around and quotes taken off). The line buffer is wiped afterwards. false: no such file.
bool ini_each(const char *path, const char *section, void (*cb)(const char *key, const char *value, void *ctx),
              void *ctx);

// Sets key in section (an empty value deletes the key), keeping comments and everything else (step 15). The file is
// rewritten line by line (path.TMP), any size.
FRESULT ini_set(const char *path, const char *section, const char *key, const char *value);

// Takes the whole section out, its header, keys and comments up to the next section (2026-10-19: removing a card).
// FR_OK also when there is no such section.
FRESULT ini_remove_section(const char *path, const char *section);

// A copy of the file (DPI.INI -> DPI.BAK before a card leaves it).
FRESULT ini_copy(const char *from, const char *to);
