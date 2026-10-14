// Line console on USB CDC: echo, backspace, Enter runs a command; greets a newly opened terminal
// (the loop that was copied into main.c of steps 02-08)

#include <stdio.h>
#include "pico/stdlib.h"
#include "console.h"

#define LINE_MAX 64

void console_poll(console_help_fn help, console_exec_fn execute) {
    static char line[LINE_MAX];
    static size_t len;
    static int last_c;
    static bool was_connected;

    // a terminal has just been opened -> greet it
    bool connected = stdio_usb_connected();
    if (connected && !was_connected) {
        help();
        printf("> ");
    }
    was_connected = connected;

    int c = getchar_timeout_us(0);
    if (c == PICO_ERROR_TIMEOUT) {
        return;
    }
    bool lf_after_cr = (c == '\n' && last_c == '\r');      // terminal sends CR LF: one Enter, not two
    last_c = c;
    if (lf_after_cr) {
        return;
    }
    if (c == '\r' || c == '\n') {
        printf("\n");
        line[len] = '\0';
        execute(line);
        len = 0;
        printf("> ");
    } else if ((c == '\b' || c == 0x7F) && len > 0) {
        len--;
        printf("\b \b");                    // erase the character in the terminal
    } else if (c >= ' ' && c < 0x7F && len < LINE_MAX - 1) {
        line[len++] = (char)c;
        putchar(c);                         // echo
    }
}

bool console_key_pressed(void) {
    return getchar_timeout_us(0) != PICO_ERROR_TIMEOUT;
}
