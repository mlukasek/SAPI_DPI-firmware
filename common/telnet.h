// The DPI console over telnet (2026-10-16): one client at a time, the same commands, help and line editing as
// on USB (common/shell), its own mode and history. Background messages go there too.
//   [console]
//   telnet=23          ; the port, 0 = off
// The password: [web] password in /DPI/SECRET.INI (asked before the prompt), without it anybody in the network
// may log in.

#pragma once

#include <stdbool.h>
#include <stdint.h>

void telnet_init(void);                 // after commands_init (the shell); listens even before Wi-Fi is up
void telnet_poll(void);                 // main loop
uint16_t telnet_port(void);             // 0 = off
bool telnet_connected(void);            // a client is logged in
const char *telnet_peer(void);          // its IP address (also before the password), "" = none
