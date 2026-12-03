// The web pages of the DPI (firmware/web_api.c): the page and its JSON API on common/web.
//   [web]
//   port=80            ; 0 = off
//   name=dpi           ; the DHCP host name: http://dpi when the router keeps a DNS of its clients
// The password: [web] password in /DPI/SECRET.INI (also for telnet).

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void web_api_init(void);                // after commands_init; the server answers once Wi-Fi is up

// for the MCP server (mcp.c): the same checks as the API (never SECRET.INI, not an image a card has open)
bool web_api_is_view(const char *cmd);  // a console command that only shows (GET /api/v1/view)
size_t web_api_files(const char *dir, char *buf, size_t size, int *status);     // a folder as JSON; status 200 ...
int web_api_read(const char *rpath, int32_t from, char *out, size_t size, size_t *len, uint32_t *total,
                 const char **msg);     // 0 or an HTTP status, *msg says why
int web_api_delete(const char *rpath, const char **msg);
// MCP write_file, move, mkdir, copy (2026-12-03): the rules of the web; 0 or an HTTP status, *msg says why
int web_api_write(const char *rpath, const void *data, size_t len, bool append, const char **msg);
int web_api_rename(const char *from, const char *to, const char **msg);
int web_api_mkdir(const char *rpath, const char **msg);
int web_api_copy(const char *from, const char *to, bool overwrite, const char **msg);   // common/filecopy.c
