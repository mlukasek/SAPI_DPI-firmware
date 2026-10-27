// The commands of the DPI console (firmware/commands.c) for common/shell.

#pragma once

#include <stdbool.h>
#include <stdint.h>

void commands_init(bool sd_mounted);    // the table to the shell, DPI.INI [console] color
void commands_cycle(uint32_t pins);     // devio cycle hook (core 1): port counters, the BFh log
bool commands_sd_mounted(void);         // the SD card mounted at the start
void commands_poll(void);               // main loop: a 'dpi restart' that is due
void commands_restart_soon(void);       // as 'dpi restart': in 1 s, from the main loop
void commands_led_poll(void);           // main loop: the LED of the DPI-1 as [bus] led says
int commands_led(void);                 // the LED now: 1 on, 0 off, -1 none (DPI-1L, not written yet)
void commands_sd_lend(bool pc);         // as 'sd pc' / 'sd sapi' (the button SW2)

// main.c
void sapi_reset_pulse(void);            // /RTL for 100 ms
void watchdog_log(void);                // the watchdog answered: into LOG.TXT with the loop parts (main.c)
void boot_print(void);                  // 'dpi boot': the start of the firmware step by step (main.c)
void loop_print(void);                  // 'bus loop': the longest parts of the main loop since the last call
