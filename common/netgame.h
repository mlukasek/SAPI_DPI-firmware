// NET: network play through a relay for the Repository API (A0h-A9h), step 14c, docs/net.md. Core 0.

#pragma once

#include <stdbool.h>
#include <stdint.h>

void netgame_poll(void);                // main loop: ends pending CREATE/JOIN, timeouts
void netgame_reset(void);               // Z80 reset or repository RESET: leave the room, forget the state
void netgame_config(const char *host, uint16_t port, bool websocket);   // default api.mzpico.com:80, WebSocket
void netgame_print(void);               // console: relay, link, state, room
