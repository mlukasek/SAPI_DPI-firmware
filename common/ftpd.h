// FTP server for the files of the SD card (2026-11-18), from the FTP server of Unicard mk4 (common/ftpd.c).
//
// DPI.INI [ftp] port=21 (0 = off). The password is the one of the web ([web] password in /DPI/SECRET.INI), the user
// name may be anything; without a password anybody may log in, as on the web and telnet. Passive (PASV, EPSV) and
// active (PORT) data connections, LIST, NLST, RETR, STOR, APPE, REST, SIZE, MDTM, DELE, MKD, RMD, RNFR, RNTO, CWD,
// CDUP, PWD, UTF-8 names (OPTS UTF8 ON). At most FTPD_SESSIONS at once.
//
// The same rules as the web (common/sdguard.c): SECRET.INI and the old /DPI.INI never, hidden and system entries
// not listed, an image an emulated card has open answers 450, its folder can not be moved, /DPI stays. STOR goes
// into ~DPIFTP.TMP and is renamed at the end: a transfer cut off leaves the old file as it was.

#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FTPD_SESSIONS 2

void ftpd_init(void);                   // after the Wi-Fi: DPI.INI [ftp] port
void ftpd_poll(void);                   // main loop: commands, one step of each transfer, timeouts
void ftpd_sd_leaving(void);             // the SD card goes to the PC: transfers stopped, files closed
void ftpd_print(void);                  // console 'ftp'
uint16_t ftpd_port(void);               // 0 = off
