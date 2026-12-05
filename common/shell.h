// Command shell of the DPI console (2026-10-16): a table of commands in groups, help made from the table, two
// modes as Cisco IOS (DPI> for everyday use, DPI# for developers after 'expert'), line editing (history, cursor
// keys, Tab completion, '?' help, Ctrl+C), optional ANSI colours. One table for the USB console now, telnet and web
// later.
//
// A command is matched by its words ("disk mount"), the longest path wins; what follows goes to the handler as
// argv (words, "quoted text" as one) and as the raw rest of the line.

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
    SH_USER = 0,                        // everyday commands
    SH_EXPERT = 1,                      // developers: 'expert' first
    SH_PROTOCOL = 2,                    // tools on the PC (zrd.py): never listed, always allowed
};

#define SH_LISTED 0x00
#define SH_ALIAS  0x10                  // an old name: works, not listed in help

typedef void (*sh_fn)(int argc, char **argv, char *raw);

typedef struct {
    const char *path;                   // "disk mount"
    const char *args;                   // "<pmd|rpd> <drive> <image> [wp]", or NULL
    const char *help;                   // one line
    uint8_t flags;                      // SH_USER/EXPERT/PROTOCOL | SH_ALIAS
    sh_fn fn;
    const char *example;                // shown by 'help <command>', or NULL
} sh_cmd_t;

typedef struct {                        // 'help' lists the groups; a group shows when one of its commands is allowed
    const char *name;                   // first word
    const char *help;
} sh_group_t;

// banner: printed when a terminal connects. Built in: help, expert, user, color, echo.
void shell_init(const sh_cmd_t *cmds, size_t n_cmds, const sh_group_t *groups, size_t n_groups,
                void (*banner)(void));
void shell_poll(void);                  // main loop: the characters waiting on the USB console
void shell_execute(char *line);         // one command line (also from code)

// More terminals (telnet): each has its own line, history, mode and colours. Background messages go to all of
// them, the output of a command only to the terminal that typed it.
typedef struct {
    void (*out)(const char *buf, int len);  // bytes to the terminal (CR LF already)
    int (*getc)(void);                      // a byte from it, -1 = none
    bool (*connected)(void);                // somebody is there (a new connection gets the banner)
} sh_io_t;
typedef struct sh_term sh_term_t;
sh_term_t *shell_term(const sh_io_t *io);   // NULL = no room
void shell_term_poll(sh_term_t *t);         // main loop

// The web: one command line, its output into buf (no prompt; ANSI colours when color). json: only the
// sh_head/sh_line blocks, as [{"name","info","s","lines":[{"l","v","s"}]}], s 1 = good (green), 2 = bad (red).
// Returns the length.
size_t shell_capture(const char *line, bool expert, bool json, bool color, char *buf, size_t size);

// A command asks (2026-12-05, 'wifi add'): the next line of its terminal goes to answer(), not to the commands; NULL
// after Ctrl+C. The question shows instead of the prompt when the command ends. secret: a '*' for each character,
// the line stays out of the history and is wiped. false: not on a terminal (the web, MCP) or echo off.
bool shell_ask(const char *question, bool secret, void (*answer)(const char *line));
bool shell_usb(void);                   // the command runs on the USB console (not telnet, not the web)

bool shell_expert(void);
void shell_set_expert(bool on);
bool shell_color(void);
void shell_set_color(bool on);
void shell_set_color_default(bool on);  // DPI.INI [console] color: for every newly connected terminal
void shell_set_echo(bool on);           // off: no echo, no prompt, no editing (tools/zrd.py line protocol)

// output with the colours of the shell (nothing when colours are off)
const char *sh_bold(void);
const char *sh_dim(void);
const char *sh_red(void);
const char *sh_green(void);
const char *sh_cyan(void);
const char *sh_off(void);
void sh_usage(const char *path);        // "usage: <path> <args>" of a command

// The look of the outputs (status, cards, ...): a heading with the name in bold, then indented lines with a label
// and a value, values in one column. Developer details (registers, counters) only when sh_detail().
#define SH_LABEL 10
void sh_head(const char *name, const char *fmt, ...);  // "NAME rest"
void sh_line(const char *label, const char *fmt, ...); // "  label      value"
void sh_hint(const char *fmt, ...);     // a grey line: what to type next
const char *sh_path(const char *path);  // "0:/TAPE/X.DTP" -> "/TAPE/X.DTP"
bool sh_detail(void);                   // expert mode: show the developer details too
bool sh_json(void);                     // shell_capture JSON: printf output is left out, use sh_line

bool sh_is(const char *arg, const char *word);   // arg (may be NULL) is the word, any case
bool shell_key_pressed(void);           // a key was pressed (thrown away); for "any key stops" loops
