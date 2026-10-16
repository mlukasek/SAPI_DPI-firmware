// The web pages of the DPI (firmware/web_api.c): the page and its JSON API on common/web.
//   [web]
//   port=80            ; 0 = off
//   name=dpi           ; the DHCP host name: http://dpi when the router keeps a DNS of its clients
// The password: [web] password in /DPI/SECRET.INI (also for telnet).

#pragma once

void web_api_init(void);                // after commands_init; the server answers once Wi-Fi is up
