// Line console on USB CDC: echo, backspace, Enter runs a command; greets a newly opened terminal

#pragma once

#include <stdbool.h>

// help: prints the list of commands (called when a terminal connects)
// execute: runs one command line (the line may be modified, e.g. by strtok)
typedef void (*console_help_fn)(void);
typedef void (*console_exec_fn)(char *line);

// Call from the main loop as often as possible. Never blocks.
void console_poll(console_help_fn help, console_exec_fn execute);

// true if a key was pressed (the key is thrown away); for "any key stops" loops
bool console_key_pressed(void);
