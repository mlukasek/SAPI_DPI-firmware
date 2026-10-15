// Repository API TCP and DNS (80h-89h), step 14b, common/net.c. Core 0.

#pragma once

#include <stdint.h>

void net_set_default(const uint8_t ip[4], uint16_t port);  // TCPOPEN target until the Z80 sets one ([net] tcp_default)
