// MCP server of the DPI (firmware/mcp.c, docs/funkce/mcp.md): POST /mcp on the web of the DPI, for AI assistants
// (Claude Code) in the local network.
//   [mcp]
//   enable=1           ; 0 = /mcp answers 404
// The password: [web] password in /DPI/SECRET.INI, sent as "Authorization: Bearer <password>".

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include "web.h"

void mcp_init(void);                    // DPI.INI [mcp], from web_api_init
bool mcp_enabled(void);
void mcp_handle(const web_req_t *q, web_resp_t *r, char *buf, size_t size);
