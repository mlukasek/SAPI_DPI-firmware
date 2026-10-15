// Line console on USB CDC: echo, backspace, Enter runs a command; greets a newly opened terminal
// (the loop that was copied into main.c of steps 02-08)

#include <stdio.h>
#include "pico/stdlib.h"
#include "console.h"

#define LINE_MAX 640     // zrdput from the PC carries 256 bytes as 512 hex digits

static bool echo = true;

void console_set_echo(bool on) {
    echo = on;
}

void console_poll(console_help_fn help, console_exec_fn execute) {
    static char line[LINE_MAX];
    static size_t len;
    static int last_c;
    static bool was_connected;

    // a terminal has just been opened -> greet it (and switch the echo back on for a human)
    bool connected = stdio_usb_connected();
    if (connected && !was_connected) {
        echo = true;
        help();
        printf("> ");
    }
    was_connected = connected;

    // take everything that is waiting, a long line from the PC should not need one main loop pass per character
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        bool lf_after_cr = (c == '\n' && last_c == '\r');  // terminal sends CR LF: one Enter, not two
        last_c = c;
        if (lf_after_cr) {
            continue;
        }
        if (c == '\r' || c == '\n') {
            if (echo) {
                printf("\n");
            }
            line[len] = '\0';
            execute(line);
            len = 0;
            if (echo) {
                printf("> ");
            }
            return;                                         // one command per call
        } else if ((c == '\b' || c == 0x7F) && len > 0) {
            len--;
            if (echo) {
                printf("\b \b");                            // erase the character in the terminal
            }
        } else if (c >= ' ' && c != 0x7F && len < LINE_MAX - 1) {   // bytes 80h-FFh too: UTF-8 (Czech names)
            line[len++] = (char)c;
            if (echo) {
                putchar(c);
            }
        }
    }
}

bool console_key_pressed(void) {
    return getchar_timeout_us(0) != PICO_ERROR_TIMEOUT;
}
