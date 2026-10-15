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

// Sets key in section (an empty value deletes the key), keeping comments and everything else (step 15).
FRESULT ini_set(const char *path, const char *section, const char *key, const char *value);
