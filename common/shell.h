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
void shell_poll(void);                  // main loop: the characters waiting on the console
void shell_execute(char *line);         // one command line (also from code)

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

bool sh_is(const char *arg, const char *word);   // arg (may be NULL) is the word, any case
bool shell_key_pressed(void);           // a key was pressed (thrown away); for "any key stops" loops
