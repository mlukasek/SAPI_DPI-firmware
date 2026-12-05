// Command shell of the DPI console (shell.h): command table, help, two modes, line editing, colours.
// Replaces common/console.c (2026-10-16). Several terminals (USB, telnet) and the web share the table: each
// terminal has its own line, history, mode and colours (sh_term_t); T is the one being served.

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "pico/stdio/driver.h"
#include "pico/stdio_usb.h"
#include "shell.h"

#define LINE_MAX 640        // zrdput from the PC carries 256 bytes as 512 hex digits
#define HIST_N 10
#define HIST_LEN 160
#define ARGV_MAX 72         // bus poke <addr> and 64 bytes (it took 13 when this was 16, the rest silently lost)
#define CANDS_MAX 40
#define HELP_COL 32         // the help column at most here (just after the longest name); lines up to 80 characters
#define TERMS 3             // USB, telnet, one spare

struct sh_term {
    const sh_io_t *io;
    bool used, expert, echo, color, json, was_connected;
    bool prompt_shown;                  // the prompt and the line are on the screen
    bool hidden;                        // a background message erased them
    bool skip_nl, ended_nl;             // the message's own leading newline is not needed; did it end with one
    char line[LINE_MAX];
    size_t len, cur;                    // bytes; the cursor is always at the start of a UTF-8 character
    char hist[HIST_N][HIST_LEN];        // [0] the oldest
    int hist_n, hist_pos;               // -1: a new line, not one from the history
    char hist_saved[HIST_LEN];          // the new line while browsing the history
    uint8_t esc;                        // 0, 1 after ESC, 2 inside ESC [ or ESC O
    char esc_kind, esc_par[8];
    uint8_t esc_n;
    char utf[4];                        // a UTF-8 character coming byte by byte
    uint8_t utf_n, utf_need;
    int last_c;
    void (*ask)(const char *answer);    // shell_ask: the next line goes here, not to the commands
    bool ask_secret;                    // the answer is a password: '*' on the screen, no history, wiped
    char ask_prompt[112];               // a password question names a network of up to 32 characters
};

static const sh_cmd_t *user_cmds;
static size_t n_user_cmds;
static const sh_group_t *user_groups;
static size_t n_user_groups;
static void (*banner_fn)(void);
static bool color_default = true;

static sh_term_t terms[TERMS];          // [0] USB
static sh_term_t web;                   // shell_capture(): no line, no prompt
static sh_term_t *T = &terms[0];        // the terminal being served
static bool busy;                       // serving T: its output goes to T only
static stdio_driver_t shell_stdio;      // the console output, see "messages in the background"

// ---- colours ----

static const char *col(const char *c) {
    return T->color ? c : "";
}
// JSON (shell_capture): red and green mark a value as bad or good, the rest goes away
#define J_RED "\x01"
#define J_GREEN "\x02"
#define J_OFF "\x03"
const char *sh_bold(void)  { return col("\x1b[1m"); }
const char *sh_dim(void)   { return col("\x1b[38;5;247m"); }   // grey that reads on black (90 was too dark)
const char *sh_red(void)   { return T->json ? J_RED : col("\x1b[31m"); }
const char *sh_green(void) { return T->json ? J_GREEN : col("\x1b[32m"); }
const char *sh_cyan(void)  { return col("\x1b[36m"); }
const char *sh_off(void)   { return T->json ? J_OFF : col("\x1b[0m"); }

bool shell_expert(void) { return T->expert; }
void shell_set_expert(bool on) { T->expert = on; }
bool shell_color(void) { return T->color; }
void shell_set_color(bool on) { T->color = on; }
void shell_set_color_default(bool on) { color_default = on; terms[0].color = on; }
void shell_set_echo(bool on) { T->echo = on; }

bool sh_is(const char *arg, const char *word) {
    return arg && !strcasecmp(arg, word);
}

bool shell_key_pressed(void) {
    return T->io && T->io->getc && T->io->getc() >= 0;
}

// ---- capture for the web: text, or the blocks of sh_head/sh_line as JSON ----

static char *cap;
static size_t cap_size, cap_n;
static bool cap_block, cap_first_block, cap_first_line;

static void cap_put(const char *s, size_t n) {
    if (!cap) return;
    if (cap_n + n > cap_size - 1) n = cap_size - 1 - cap_n;
    memcpy(cap + cap_n, s, n);
    cap_n += n;
    cap[cap_n] = 0;
}

static void cap_str(const char *s) {
    cap_put(s, strlen(s));
}

// a JSON string; returns 0, or 1 / 2 when the text had red / green in it
static int cap_json(const char *s) {
    int state = 0;
    cap_put("\"", 1);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == 1) state = 2;
        else if (c == 2) state = state ? state : 1;
        else if (c == 3) continue;
        else if (c == '"' || c == '\\') { cap_put("\\", 1); cap_put((const char *)&c, 1); }
        else if (c == '\n') cap_put("\\n", 2);
        else if (c < 0x20) continue;
        else cap_put((const char *)&c, 1);
    }
    cap_put("\"", 1);
    return state == 2 ? 2 : state;      // 2 = bad wins over 1 = good
}

static void cap_close_block(void) {
    if (cap_block) cap_str("]}");
    cap_block = false;
}

static void cap_open_block(const char *name, const char *info) {
    cap_close_block();
    cap_str(cap_first_block ? "{\"name\":" : ",{\"name\":");
    cap_first_block = false;
    cap_json(name);
    cap_str(",\"info\":");
    int st = cap_json(info);
    char b[16];
    snprintf(b, sizeof(b), ",\"s\":%d", st == 2 ? 2 : st == 1 ? 1 : 0);
    cap_str(b);
    cap_str(",\"lines\":[");
    cap_block = true;
    cap_first_line = true;
}

// ---- the look of the outputs: a heading, then "  label      value" lines ----

void sh_head(const char *name, const char *fmt, ...) {
    static char v[160];                 // static: core 0 has 2 KB of stack
    v[0] = 0;
    if (fmt && fmt[0]) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(v, sizeof(v), fmt, ap);
        va_end(ap);
    }
    if (T->json) {
        cap_open_block(name, v);
        return;
    }
    printf("%s%s%s%s%s\n", sh_bold(), name, sh_off(), v[0] ? " " : "", v);
}

void sh_line(const char *label, const char *fmt, ...) {
    static char v[200];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v, sizeof(v), fmt, ap);
    va_end(ap);
    if (T->json) {
        if (!cap_block) cap_open_block("", "");
        cap_str(cap_first_line ? "{\"l\":" : ",{\"l\":");
        cap_first_line = false;
        cap_json(label);
        cap_str(",\"v\":");
        int st = cap_json(v);
        cap_str(st == 2 ? ",\"s\":2}" : st == 1 ? ",\"s\":1}" : "}");
        return;
    }
    printf("  %-*s %s\n", SH_LABEL, label, v);
}

void sh_hint(const char *fmt, ...) {
    if (T->json) return;
    printf("%s", sh_dim());
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("%s\n", sh_off());
}

const char *sh_path(const char *p) {
    return p && p[0] && p[1] == ':' ? p + 2 : (p ? p : "");
}

bool sh_detail(void) {
    return T->expert;
}

bool sh_json(void) {
    return T->json;
}

// ---- built-in commands ----

static void cmd_help(int argc, char **argv, char *raw);
static void cmd_expert(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    T->expert = true;
    printf("expert mode: developer commands on ('user' goes back)\n");
}
static void cmd_user(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    T->expert = false;
}
static void cmd_color(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc == 1 && (sh_is(argv[0], "on") || sh_is(argv[0], "off"))) {
        T->color = sh_is(argv[0], "on");
    } else if (argc) {
        sh_usage("color");
        return;
    }
    printf("colours %s%s%s\n", sh_green(), T->color ? "on" : "off", sh_off());
}
static void cmd_echo(int argc, char **argv, char *raw) {      // tools/zrd.py switches it off for its line protocol
    (void)raw;
    T->echo = !(argc && sh_is(argv[0], "off"));
}

static const sh_cmd_t builtin_cmds[] = {
    {"help", "[command]", "commands, or the details of one", SH_USER, cmd_help, "help disk mount"},
    {"expert", NULL, "developer commands on (prompt DPI#)", SH_USER, cmd_expert, NULL},
    {"enable", NULL, "= expert", SH_USER | SH_ALIAS, cmd_expert, NULL},
    {"user", NULL, "developer commands off (prompt DPI>)", SH_USER, cmd_user, NULL},
    {"exit", NULL, "= user", SH_USER | SH_ALIAS, cmd_user, NULL},
    {"disable", NULL, "= user", SH_USER | SH_ALIAS, cmd_user, NULL},
    {"color", "[on|off]", "ANSI colours of this terminal", SH_USER, cmd_color, NULL},
    {"echo", "on|off", "echo and prompt (tools on the PC)", SH_PROTOCOL, cmd_echo, NULL},
};
static const sh_group_t builtin_groups[] = {
    {"help", "commands, or the details of one ('help disk', 'disk ?')"},
    {"expert", "developer commands on; 'user' turns them off"},
    {"color", "ANSI colours on or off"},
};
#define N_BUILTIN (sizeof(builtin_cmds) / sizeof(builtin_cmds[0]))
#define N_BUILTIN_GROUPS (sizeof(builtin_groups) / sizeof(builtin_groups[0]))

static size_t n_cmds(void) { return n_user_cmds + N_BUILTIN; }
static const sh_cmd_t *cmd_at(size_t i) {
    return i < n_user_cmds ? &user_cmds[i] : &builtin_cmds[i - n_user_cmds];
}
static size_t n_groups(void) { return n_user_groups + N_BUILTIN_GROUPS; }
static const sh_group_t *group_at(size_t i) {
    return i < n_user_groups ? &user_groups[i] : &builtin_groups[i - n_user_groups];
}

// ---- the terminals ----

static void usb_out(const char *buf, int n) {
    stdio_usb.out_chars(buf, n);
}
static int usb_getc(void) {
    char c;
    return stdio_usb.in_chars(&c, 1) == 1 ? (unsigned char)c : -1;
}
static bool usb_connected(void) {
    return stdio_usb_connected();
}
static const sh_io_t usb_io = {usb_out, usb_getc, usb_connected};

static void term_reset(sh_term_t *t) {
    t->echo = true;
    t->expert = false;
    t->color = color_default;
    t->len = t->cur = 0;
    t->hist_pos = -1;
    t->esc = t->utf_need = 0;
    t->prompt_shown = t->hidden = false;
}

static void web_out(const char *buf, int n) {
    if (!T->json) cap_put(buf, (size_t)n);  // JSON: only sh_head/sh_line write, other output is left out
}
static const sh_io_t web_io = {web_out, NULL, NULL};

void shell_init(const sh_cmd_t *cmds, size_t n, const sh_group_t *groups, size_t ng, void (*banner)(void)) {
    user_cmds = cmds;
    n_user_cmds = n;
    user_groups = groups;
    n_user_groups = ng;
    banner_fn = banner;
    terms[0].used = true;
    terms[0].io = &usb_io;
    term_reset(&terms[0]);
    terms[0].hist_n = 0;
    web.used = true;
    web.io = &web_io;
    stdio_set_driver_enabled(&stdio_usb, false);     // the console output through out_chars() below
    stdio_set_driver_enabled(&shell_stdio, true);
}

sh_term_t *shell_term(const sh_io_t *io) {
    for (int i = 1; i < TERMS; i++) {
        if (!terms[i].used) {
            terms[i].used = true;
            terms[i].io = io;
            term_reset(&terms[i]);
            return &terms[i];
        }
    }
    return NULL;
}

// ---- the table ----

static int level(const sh_cmd_t *c) { return c->flags & 0x0F; }
static bool allowed(const sh_cmd_t *c) { return level(c) != SH_EXPERT || T->expert; }
static bool listed(const sh_cmd_t *c) { return !(c->flags & SH_ALIAS) && level(c) != SH_PROTOCOL && allowed(c); }

static int n_words(const char *p) {
    int n = 0;
    while (*p) {
        while (*p == ' ') p++;
        if (!*p) break;
        n++;
        while (*p && *p != ' ') p++;
    }
    return n;
}

static const char *word(const char *p, int k, size_t *n) {      // k-th word of a path
    for (int i = 0;; i++) {
        while (*p == ' ') p++;
        const char *w = p;
        while (*p && *p != ' ') p++;
        if (i == k || !*p) {
            *n = (i == k) ? (size_t)(p - w) : 0;
            return w;
        }
    }
}

static bool word_eq(const char *w, size_t n, const char *tok) {
    return strlen(tok) == n && !strncasecmp(w, tok, n);
}

// the path is the first k tokens: k, or 0
static int match(const sh_cmd_t *c, char **tok, int ntok) {
    int k = n_words(c->path);
    if (k > ntok) return 0;
    for (int i = 0; i < k; i++) {
        size_t n;
        const char *w = word(c->path, i, &n);
        if (!word_eq(w, n, tok[i])) return 0;
    }
    return k;
}

// the longest path among the first tokens
static const sh_cmd_t *find(char **tok, int ntok, int *depth) {
    const sh_cmd_t *best = NULL;
    *depth = 0;
    for (size_t i = 0; i < n_cmds(); i++) {
        int k = match(cmd_at(i), tok, ntok);
        if (k > *depth) {
            *depth = k;
            best = cmd_at(i);
        }
    }
    return best;
}

// the path starts with the k tokens (and is longer)
static bool under(const sh_cmd_t *c, char **tok, int k) {
    if (n_words(c->path) <= k) return false;
    for (int i = 0; i < k; i++) {
        size_t n;
        const char *w = word(c->path, i, &n);
        if (!word_eq(w, n, tok[i])) return false;
    }
    return true;
}

static const sh_group_t *group(const char *w, size_t n) {
    for (size_t i = 0; i < n_groups(); i++) {
        if (word_eq(w, n, group_at(i)->name)) return group_at(i);
    }
    return NULL;
}

static bool tok_over;                   // the last tokenize() left words out (more than max)

// words, "quoted text" as one word (the quotes go away)
static int tokenize(char *s, char **argv, int max) {
    int n = 0;
    while (*s && n < max) {
        while (*s == ' ' || *s == '\t') s++;
        if (!*s) break;
        if (*s == '"') {
            argv[n++] = ++s;
            while (*s && *s != '"') s++;
        } else {
            argv[n++] = s;
            while (*s && *s != ' ' && *s != '\t') s++;
        }
        if (*s) *s++ = 0;
    }
    while (*s == ' ' || *s == '\t') s++;
    tok_over = *s != 0;
    return n;
}

// ---- help ----

// a list: "  name args   help", the help column just after the longest name (at most HELP_COL)
static int help_col;

static int entry_w(const char *left1, const char *left2) {
    return 2 + (int)strlen(left1) + (left2[0] ? 1 + (int)strlen(left2) : 0);
}

static void col_fit(const char *left1, const char *left2) {     // call for every entry, then print them
    int w = entry_w(left1, left2) + 3;
    if (w > help_col) help_col = w < HELP_COL ? w : HELP_COL;
}

static void print_entry(const char *left1, const char *left2, const char *help) {
    int w = entry_w(left1, left2);
    printf("  %s%s%s%s%s", sh_bold(), left1, sh_off(), left2[0] ? " " : "", left2);
    if (w > help_col - 2) {                     // too long: the help on the next line
        printf("\n");
        w = 0;
    }
    printf("%*s%s\n", help_col - w, "", help);
}

static void print_cmd(const sh_cmd_t *c) {
    print_entry(c->path, c->args ? c->args : "", c->help);
}

void sh_usage(const char *path) {
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        if (!strcmp(c->path, path)) {
            printf("usage: %s%s%s\n", c->path, c->args ? " " : "", c->args ? c->args : "");
            return;
        }
    }
}

// does the group have a command that 'help' may list (only_user: and none of them is a developer one)
static bool group_shown(const sh_group_t *g, bool user_only) {
    bool any = false;
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        size_t n;
        const char *w = word(c->path, 0, &n);
        if (!listed(c) || !word_eq(w, n, g->name)) continue;
        if (level(c) == SH_USER) return true;
        any = true;
    }
    return any && !user_only;
}

static void help_groups(void) {
    help_col = 0;
    for (size_t i = 0; i < n_groups(); i++) {
        if (group_shown(group_at(i), !T->expert)) col_fit(group_at(i)->name, "");
    }
    printf("Commands:\n");
    for (size_t i = 0; i < n_groups(); i++) {
        if (group_shown(group_at(i), true)) print_entry(group_at(i)->name, "", group_at(i)->help);
    }
    if (T->expert) {
        printf("Developer commands:\n");
        for (size_t i = 0; i < n_groups(); i++) {
            const sh_group_t *g = group_at(i);
            if (group_shown(g, false) && !group_shown(g, true)) print_entry(g->name, "", g->help);
        }
    }
    printf("%s'help <command>' or '<command> ?' for more, Tab completes, Ctrl+C clears the line.%s\n", sh_dim(),
           sh_off());
    if (!T->expert) printf("%s'expert' adds the developer commands.%s\n", sh_dim(), sh_off());
}

// help for the words tok[0..n-1]: one command in detail, or the commands under them
static void help_for(char **tok, int n) {
    if (n == 0) {
        help_groups();
        return;
    }
    int depth;
    const sh_cmd_t *exact = find(tok, n, &depth);
    if (exact && depth != n) exact = NULL;
    int subs = 0;
    for (size_t i = 0; i < n_cmds(); i++) {
        if (listed(cmd_at(i)) && under(cmd_at(i), tok, n)) subs++;
    }
    if (exact && !allowed(exact)) {
        printf("'%s' is a developer command: type 'expert' first\n", exact->path);
        return;
    }
    if (!exact && !subs) {
        printf("no command '%s'", tok[0]);
        for (int i = 1; i < n; i++) printf(" %s", tok[i]);
        printf(", type help\n");
        return;
    }
    if (exact) {
        printf("%s%s%s%s%s\n", sh_bold(), exact->path, sh_off(), exact->args ? " " : "", exact->args ? exact->args : "");
        printf("  %s\n", exact->help);
        if (exact->example) printf("  %sexample:%s %s\n", sh_dim(), sh_off(), exact->example);
    } else if (n == 1) {
        const sh_group_t *g = group(tok[0], strlen(tok[0]));
        if (g) printf("%s\n", g->help);
    }
    help_col = 0;
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        if (listed(c) && under(c, tok, n)) col_fit(c->path, c->args ? c->args : "");
    }
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        if (listed(c) && under(c, tok, n)) print_cmd(c);
    }
}

static void cmd_help(int argc, char **argv, char *raw) {
    (void)raw;
    help_for(argv, argc);
}

// ---- running a line ----

// after a command typed alone ("ramdisk", "time"): a grey line with what else it has ("ramdisk flush, save, ...")
static void hint_more(const sh_cmd_t *cmd, char **tok, int k) {
    static char b[200];             // static: core 0 has 2 KB of stack
    size_t m = 0;
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        if (!listed(c) || !under(c, tok, k) || n_words(c->path) != k + 1) continue;
        size_t wn;
        const char *w = word(c->path, k, &wn);
        int r = snprintf(b + m, sizeof(b) - m, "%s%.*s", m ? ", " : "", (int)wn, w);
        if (r < 0 || (size_t)r >= sizeof(b) - m) break;
        m += (size_t)r;
    }
    if (!m) return;
    size_t pl = strlen(cmd->path);
    if (2 + 6 + pl + 1 + m + 9 + pl + 2 <= 80) sh_hint("  also: %s %s  ('help %s')", cmd->path, b, cmd->path);
    else sh_hint("  also: %s %s", cmd->path, b);
}

void shell_execute(char *ln) {
    static char copy[LINE_MAX];
    snprintf(copy, sizeof(copy), "%s", ln);
    char *tok[ARGV_MAX];
    int n = tokenize(copy, tok, ARGV_MAX);
    if (n == 0) return;
    if (tok_over) {
        printf("too many words, at most %d\n", ARGV_MAX);
        return;
    }
    size_t l = strlen(ln);
    while (l && ln[l - 1] == ' ') l--;
    if (l && ln[l - 1] == '?' && (l == 1 || ln[l - 2] == ' ')) {   // "disk ?" as Enter: the same as help disk
        help_for(tok, n - 1);
        return;
    }
    int depth;
    const sh_cmd_t *c = find(tok, n, &depth);
    if (!c) {
        printf("unknown command '%s', type help\n", tok[0]);
        return;
    }
    if (!allowed(c)) {
        printf("'%s' is a developer command: type 'expert' first\n", c->path);
        return;
    }
    if (!c->args && n > depth) {                    // takes no arguments: a misspelt subcommand
        printf("'%s %s' is not a command; 'help %s' lists them\n", c->path, tok[depth], c->path);
        return;
    }
    char *raw = ln;                                 // the rest of the line after the path, as typed
    for (int i = 0; i < depth; i++) {
        while (*raw == ' ' || *raw == '\t') raw++;
        while (*raw && *raw != ' ' && *raw != '\t') raw++;
    }
    while (*raw == ' ' || *raw == '\t') raw++;
    c->fn(n - depth, tok + depth, raw);
    if (T->echo && n == depth && !(c->flags & SH_ALIAS)) hint_more(c, tok, depth);
}

size_t shell_capture(const char *ln, bool expert, bool json, bool color, char *buf, size_t size) {
    static char copy[LINE_MAX];
    sh_term_t *prev = T;
    bool was_busy = busy;
    T = &web;
    busy = true;
    web.expert = expert;
    web.json = json;
    web.echo = false;
    web.color = color && !json;
    cap = buf;
    cap_size = size;
    cap_n = 0;
    buf[0] = 0;
    cap_block = false;
    cap_first_block = true;
    if (json) cap_str("[");
    snprintf(copy, sizeof(copy), "%s", ln);
    shell_execute(copy);
    if (json) {
        cap_close_block();
        cap_str("]");
    }
    cap = NULL;
    T = prev;
    busy = was_busy;
    return cap_n;
}

// ---- messages in the background ----
//
// The modules print whenever something happens ("[config] NTP: ...", "[zrd] ..."), mostly from the main loop
// while a prompt waits with a half-typed line. All console output therefore goes through this filter driver
// (in front of stdio_usb). Output while a terminal is served goes to that terminal only. Output from outside
// goes to every terminal: it first erases the prompt line there, and the next poll of that terminal draws the
// prompt and the line again below the message.

static void bg_out(sh_term_t *t, const char *buf, int n) {
    if (t->prompt_shown && !t->hidden && t->echo) {
        t->io->out("\r\x1b[K", 4);
        t->hidden = t->skip_nl = true;
    }
    if (t->hidden && t->skip_nl) {
        while (n && (*buf == '\r' || *buf == '\n')) {
            buf++;
            n--;
        }
        if (n) t->skip_nl = false;
    }
    if (n <= 0) return;
    if (t->hidden) t->ended_nl = buf[n - 1] == '\n';
    t->io->out(buf, n);
}

static void out_chars(const char *buf, int n) {
    if (busy) {
        T->io->out(buf, n);
        return;
    }
    for (int i = 0; i < TERMS; i++) {
        sh_term_t *t = &terms[i];
        if (t->used && (i == 0 || t->io->connected())) bg_out(t, buf, n);     // USB as before: always
    }
}

static void out_flush(void) {
    if (stdio_usb.out_flush) stdio_usb.out_flush();
}

static int in_chars(char *buf, int len) {
    return stdio_usb.in_chars(buf, len);
}

static stdio_driver_t shell_stdio = {
    .out_chars = out_chars,
    .out_flush = out_flush,
    .in_chars = in_chars,
#if PICO_STDIO_ENABLE_CRLF_SUPPORT
    .crlf_enabled = PICO_STDIO_DEFAULT_CRLF,
#endif
};

// ---- line editing ----

static void prompt(void) {
    if (T->ask) printf("%s", T->ask_prompt);
    else printf("%s%sDPI%c%s ", sh_bold(), T->expert ? sh_red() : sh_cyan(), T->expert ? '#' : '>', sh_off());
    T->prompt_shown = true;
}

bool shell_ask(const char *question, bool secret, void (*answer)(const char *line)) {
    if (T == &web || !T->echo || !answer) return false;
    T->ask = answer;
    T->ask_secret = secret;
    snprintf(T->ask_prompt, sizeof(T->ask_prompt), "%s", question);
    return true;
}

bool shell_usb(void) {
    return T == &terms[0];
}

// The answer of shell_ask: the line (NULL after Ctrl+C) to the command that asked, not to the history; a secret one
// is wiped afterwards
static void answer(bool cancelled) {
    void (*cb)(const char *) = T->ask;
    bool secret = T->ask_secret;
    T->ask = NULL;
    T->ask_secret = false;
    T->line[T->len] = '\0';
    cb(cancelled ? NULL : T->line);
    if (secret) memset(T->line, 0, sizeof(T->line));
    T->len = T->cur = 0;
    T->hist_pos = -1;
}

static bool cont(char c);

// A password being typed: only appending and Backspace, a '*' for each character, Ctrl+C cancels; cursor keys and
// the rest of escape sequences do nothing (key() has taken them apart before)
static void secret_key(int c) {
    if (c == 0x03) {
        printf("^C\n");
        answer(true);
        prompt();
        return;
    }
    if (c == '\b' || c == 0x7F) {
        if (T->len) {
            while (T->len > 1 && cont(T->line[T->len - 1])) T->len--;
            T->len--;
            printf("\b \b");
        }
    } else if (c >= ' ' && T->len < LINE_MAX - 1) {
        T->line[T->len++] = (char)c;
        if (!cont((char)c)) printf("*");
    }
    T->cur = T->len;
}

static bool cont(char c) {                      // a UTF-8 continuation byte
    return ((uint8_t)c & 0xC0) == 0x80;
}

static size_t cols(const char *s, size_t n) {   // characters on the screen
    size_t k = 0;
    for (size_t i = 0; i < n; i++) k += !cont(s[i]);
    return k;
}

static void left(size_t n) {
    if (n) printf("\x1b[%uD", (unsigned)n);
}

// line[from..] again, the old rest of the line erased, the cursor back to cur
static void redraw_from(size_t from) {
    printf("%.*s", (int)(T->len - from), T->line + from);
    printf("\x1b[K");
    left(cols(T->line + T->cur, T->len - T->cur));
}

static void redraw_all(void) {
    printf("\r");
    prompt();
    redraw_from(0);
}

static void insert(const char *s, size_t n) {
    if (T->len + n >= LINE_MAX) return;
    memmove(T->line + T->cur + n, T->line + T->cur, T->len - T->cur);
    memcpy(T->line + T->cur, s, n);
    T->len += n;
    size_t from = T->cur;
    T->cur += n;
    if (T->cur == T->len) printf("%.*s", (int)n, s);   // typing at the end: plain echo
    else redraw_from(from);
}

static void erase(size_t from, size_t to) {     // bytes [from, to), the cursor ends at from
    if (to <= from) return;
    left(cols(T->line + from, T->cur - from));
    memmove(T->line + from, T->line + to, T->len - to);
    T->len -= to - from;
    T->cur = from;
    redraw_from(T->cur);
}

static size_t prev_char(size_t i) {
    while (i > 0 && cont(T->line[--i])) {}
    return i;
}

static size_t next_char(size_t i) {
    if (i < T->len) i++;
    while (i < T->len && cont(T->line[i])) i++;
    return i;
}

static void set_line(const char *s) {
    left(cols(T->line, T->cur));
    snprintf(T->line, sizeof(T->line), "%s", s);
    T->len = T->cur = strlen(T->line);
    redraw_from(0);
}

static void history_add(void) {
    if (!T->len || T->len >= HIST_LEN) return;
    if (T->hist_n && !strcmp(T->hist[T->hist_n - 1], T->line)) return;
    if (T->hist_n == HIST_N) {
        memmove(T->hist[0], T->hist[1], sizeof(T->hist[0]) * (HIST_N - 1));
        T->hist_n--;
    }
    memcpy(T->hist[T->hist_n], T->line, T->len + 1);
    T->hist_n++;
}

static void history(int dir) {                  // +1 older, -1 newer
    int pos = T->hist_pos + dir;
    if (pos >= T->hist_n || pos < -1) return;
    if (T->hist_pos == -1) snprintf(T->hist_saved, sizeof(T->hist_saved), "%.*s", (int)T->len, T->line);
    T->hist_pos = pos;
    set_line(pos < 0 ? T->hist_saved : T->hist[T->hist_n - 1 - pos]);
}

// what may follow the line before the cursor: the words of the commands (completion, '?')
typedef struct {
    const char *w;
    size_t n;
    const char *help;
} cand_t;

static cand_t cands[CANDS_MAX];
static int n_cands;
static const sh_cmd_t *cand_exact;              // the words before the partial one are a command
static const char *cand_partial;

static void collect(void) {
    static char copy[LINE_MAX];
    snprintf(copy, sizeof(copy), "%.*s", (int)T->cur, T->line);
    bool space = T->cur == 0 || T->line[T->cur - 1] == ' ';
    char *tok[ARGV_MAX];
    int n = tokenize(copy, tok, ARGV_MAX);
    int k = space ? n : n - 1;                  // the complete words
    cand_partial = space ? "" : tok[n - 1];
    size_t pl = strlen(cand_partial);
    n_cands = 0;
    int depth;
    cand_exact = find(tok, k, &depth);
    if (cand_exact && (depth != k || !allowed(cand_exact))) cand_exact = NULL;
    for (size_t i = 0; i < n_cmds(); i++) {
        const sh_cmd_t *c = cmd_at(i);
        if (!listed(c) || !under(c, tok, k)) continue;
        size_t wn;
        const char *w = word(c->path, k, &wn);
        if (wn < pl || strncasecmp(w, cand_partial, pl)) continue;
        int j;
        for (j = 0; j < n_cands && !(cands[j].n == wn && !strncmp(cands[j].w, w, wn)); j++) {}
        const char *help = NULL;
        if (k == 0) {
            const sh_group_t *g = group(w, wn);
            help = g ? g->help : c->help;
        } else if (n_words(c->path) == k + 1) {
            help = c->help;
        }
        if (j == n_cands) {
            if (n_cands == CANDS_MAX) continue;
            cands[n_cands++] = (cand_t){w, wn, help ? help : "..."};
        } else if (help) {
            cands[j].help = help;
        }
    }
}

static void key_help(void) {                    // '?': what fits here
    printf("?\n");
    collect();
    help_col = 0;
    for (int i = 0; i < n_cands; i++) {
        char w[24];
        snprintf(w, sizeof(w), "%.*s", (int)cands[i].n, cands[i].w);
        col_fit(w, "");
    }
    if (cand_exact && !cand_partial[0]) col_fit(cand_exact->args ? cand_exact->args : "<Enter>", "");
    for (int i = 0; i < n_cands; i++) {
        char w[24];
        snprintf(w, sizeof(w), "%.*s", (int)cands[i].n, cands[i].w);
        print_entry(w, "", cands[i].help);
    }
    if (cand_exact && !cand_partial[0]) {
        if (cand_exact->args) print_entry(cand_exact->args, "", cand_exact->help);
        else print_entry("<Enter>", "", cand_exact->help);
    }
    if (!n_cands && !cand_exact) printf("  %snothing fits here%s\n", sh_dim(), sh_off());
    redraw_all();
}

static void key_tab(void) {
    collect();
    if (!n_cands) return;
    size_t pl = strlen(cand_partial);
    size_t common = cands[0].n;                 // the longest prefix of all candidates
    for (int i = 1; i < n_cands; i++) {
        size_t j = 0;
        while (j < common && j < cands[i].n && cands[i].w[j] == cands[0].w[j]) j++;
        common = j;
    }
    if (n_cands == 1) {
        insert(cands[0].w + pl, cands[0].n - pl);
        if (T->cur == T->len || T->line[T->cur] != ' ') insert(" ", 1);
    } else if (common > pl) {
        insert(cands[0].w + pl, common - pl);
    } else {
        printf("\n");
        for (int i = 0; i < n_cands; i++) printf("%.*s%s", (int)cands[i].n, cands[i].w, i + 1 < n_cands ? "  " : "\n");
        redraw_all();
    }
}

static void escape(char kind, const char *par, char fin) {
    if (fin == 'A') history(1);
    else if (fin == 'B') history(-1);
    else if (fin == 'C' && T->cur < T->len) {
        printf("\x1b[C");
        T->cur = next_char(T->cur);
    } else if (fin == 'D' && T->cur > 0) {
        printf("\x1b[D");
        T->cur = prev_char(T->cur);
    } else if (fin == 'H' || (fin == '~' && (!strcmp(par, "1") || !strcmp(par, "7")))) {
        left(cols(T->line, T->cur));
        T->cur = 0;
    } else if (fin == 'F' || (fin == '~' && (!strcmp(par, "4") || !strcmp(par, "8")))) {
        printf("%.*s", (int)(T->len - T->cur), T->line + T->cur);
        T->cur = T->len;
    } else if (fin == '~' && !strcmp(par, "3")) {
        erase(T->cur, next_char(T->cur));
    }
    (void)kind;
}

static void enter(void) {
    T->prompt_shown = false;
    if (T->echo) printf("\n");
    T->line[T->len] = '\0';
    if (T->ask) {                       // the answer to a question of the last command (shell_ask)
        answer(false);
        T->esc = 0;
        if (T->echo) prompt();
        return;
    }
    if (T->echo) history_add();
    T->hist_pos = -1;
    shell_execute(T->line);
    T->len = T->cur = 0;
    T->esc = 0;
    if (T->echo) prompt();
}

static void key(int c) {
    if (T->esc == 1) {
        T->esc = (c == '[' || c == 'O') ? 2 : 0;
        T->esc_kind = (char)c;
        T->esc_n = 0;
        return;
    }
    if (T->esc == 2) {
        if (c >= 0x40 && c <= 0x7E) {
            T->esc_par[T->esc_n] = 0;
            T->esc = 0;
            if (!T->ask_secret) escape(T->esc_kind, T->esc_par, (char)c);
        } else if (T->esc_n < sizeof(T->esc_par) - 1) {
            T->esc_par[T->esc_n++] = (char)c;
        }
        return;
    }
    if (T->ask_secret && c != 0x1B) {
        secret_key(c);
        return;
    }
    if (T->utf_need) {                                      // the rest of a UTF-8 character
        if (!cont((char)c)) {
            T->utf_need = 0;
        } else {
            T->utf[T->utf_n++] = (char)c;
            if (--T->utf_need == 0) insert(T->utf, T->utf_n);
            return;
        }
    }
    switch (c) {
    case 0x1B: T->esc = 1; break;
    case 0x01: left(cols(T->line, T->cur)); T->cur = 0; break;                           // Ctrl+A
    case 0x05: printf("%.*s", (int)(T->len - T->cur), T->line + T->cur); T->cur = T->len; break;   // Ctrl+E
    case 0x02: escape('[', "", 'D'); break;                                              // Ctrl+B
    case 0x06: escape('[', "", 'C'); break;                                              // Ctrl+F
    case 0x10: history(1); break;                                                        // Ctrl+P
    case 0x0E: history(-1); break;                                                       // Ctrl+N
    case 0x03:                                                                           // Ctrl+C
        printf("^C\n");
        if (T->ask) answer(true);       // the question of a command: cancelled
        T->len = T->cur = 0;
        T->hist_pos = -1;
        prompt();
        break;
    case 0x0C: printf("\x1b[2J\x1b[H"); redraw_all(); break;                             // Ctrl+L
    case 0x15: erase(0, T->cur); break;                                                  // Ctrl+U
    case 0x0B: erase(T->cur, T->len); break;                                             // Ctrl+K
    case 0x17: {                                                                         // Ctrl+W
        size_t i = T->cur;
        while (i > 0 && T->line[i - 1] == ' ') i--;
        while (i > 0 && T->line[i - 1] != ' ') i--;
        erase(i, T->cur);
        break;
    }
    case 0x04: erase(T->cur, next_char(T->cur)); break;                                  // Ctrl+D
    case '\t': if (!T->ask) key_tab(); break;
    case '\b':
    case 0x7F:
        if (T->cur == T->len && T->len > 0 && !cont(T->line[T->len - 1]) && (uint8_t)T->line[T->len - 1] < 0x80) {
            T->len = --T->cur;
            printf("\b \b");                                                             // plain, at the end
        } else if (T->cur > 0) {
            erase(prev_char(T->cur), T->cur);
        }
        break;
    case '?': {
        int quotes = 0;
        for (size_t i = 0; i < T->cur; i++) quotes += T->line[i] == '"';
        if ((quotes & 1) || T->ask) insert("?", 1);                                      // inside "text", an answer
        else key_help();
        break;
    }
    default:
        if (c >= 0xC0 && c < 0xF8) {                        // the first byte of a longer UTF-8 character
            T->utf[0] = (char)c;
            T->utf_n = 1;
            T->utf_need = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
        } else if (c >= ' ' && c < 0x7F) {
            char ch = (char)c;
            insert(&ch, 1);
        }
        break;
    }
}

static void poll(void) {
    // a terminal has just been opened: greet it, everyday mode, echo on for a human
    bool connected = T->io->connected();
    if (!connected) T->prompt_shown = false;
    if (connected && !T->was_connected) {
        term_reset(T);
        if (banner_fn) banner_fn();
        prompt();
    }
    T->was_connected = connected;
    if (!connected) return;

    // take everything that is waiting, a long line from the PC should not need one main loop pass per character
    int c;
    while ((c = T->io->getc()) >= 0) {
        bool lf_after_cr = (c == '\n' && T->last_c == '\r');   // terminal sends CR LF: one Enter, not two
        T->last_c = c;
        if (lf_after_cr) continue;
        if (c == '\r' || c == '\n') {
            enter();
            return;                                         // one command per call
        }
        if (!T->echo) {                                     // a tool on the PC: no editing, keep every byte
            if (c >= ' ' && T->len < LINE_MAX - 1) T->line[T->len++] = (char)c;
            T->cur = T->len;
            continue;
        }
        key(c);
    }
}

void shell_term_poll(sh_term_t *t) {
    T = t;
    busy = true;
    if (t->hidden) {                    // a message came in the background: the prompt and the line again below it
        t->hidden = false;
        if (!t->ended_nl) printf("\n");
        redraw_all();
    }
    poll();
    busy = false;
    T = &terms[0];
}

void shell_poll(void) {
    shell_term_poll(&terms[0]);
}
