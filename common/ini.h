// INI files on the SD card (core 0, FatFs): "[section]", "key = value", ';' or '#' comments, values may be quoted.

#pragma once

#include <stdbool.h>
#include <stddef.h>

// Reads key from section into out (cut to size - 1). false if the file, section or key is missing.
// The line buffer is wiped afterwards: the value may be a password.
bool ini_get(const char *path, const char *section, const char *key, char *out, size_t size);
