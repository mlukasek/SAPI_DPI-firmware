// Command shell of the DPI console (shell.h): command table, help, two modes, line editing, colours.
// Replaces common/console.c (2026-10-16).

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
#define ARGV_MAX 16
#define CANDS_MAX 40
#define HELP_COL 32         // the help column at most here (just after the longest name); lines up to 80 characters


static const sh_cmd_t *user_cmds;
static size_t n_user_cmds;
static const sh_group_t *user_groups;
static size_t n_user_groups;
static void (*banner_fn)(void);

static bool expert, echo = true, color = true, color_default = true;
static stdio_driver_t shell_stdio;     // the console output, below at the background messages

static char line[LINE_MAX];
static size_t len, cur;                 // bytes; the cursor is always at the start of a UTF-8 character
static char hist[HIST_N][HIST_LEN];     // [0] the oldest
static int hist_n, hist_pos = -1;       // -1: a new line, not one from the history
static char hist_saved[HIST_LEN];       // the new line while browsing the history
static uint8_t esc;                     // 0, 1 after ESC, 2 inside ESC [ or ESC O
static char esc_kind, esc_par[8];
static uint8_t esc_n;
static char utf[4];                     // a UTF-8 character coming byte by byte
static uint8_t utf_n, utf_need;

// ---- colours ----

static const char *col(const char *c) {
    return color ? c : "";
}
const char *sh_bold(void)  { return col("\x1b[1m"); }
const char *sh_dim(void)   { return col("\x1b[38;5;247m"); }   // grey that reads on black (90 was too dark)
const char *sh_red(void)   { return col("\x1b[31m"); }
const char *sh_green(void) { return col("\x1b[32m"); }
const char *sh_cyan(void)  { return col("\x1b[36m"); }
const char *sh_off(void)   { return col("\x1b[0m"); }

bool shell_expert(void) { return expert; }
void shell_set_expert(bool on) { expert = on; }
bool shell_color(void) { return color; }
void shell_set_color(bool on) { color = on; }
void shell_set_color_default(bool on) { color = color_default = on; }
void shell_set_echo(bool on) { echo = on; }

bool sh_is(const char *arg, const char *word) {
    return arg && !strcasecmp(arg, word);
}

bool shell_key_pressed(void) {
    return getchar_timeout_us(0) != PICO_ERROR_TIMEOUT;
}

// ---- the look of the outputs: a heading, then "  label      value" lines ----

void sh_head(const char *name, const char *fmt, ...) {
    printf("%s%s%s", sh_bold(), name, sh_off());
    if (fmt && fmt[0]) {
        printf(" ");
        va_list ap;
        va_start(ap, fmt);
        vprintf(fmt, ap);
        va_end(ap);
    }
    printf("\n");
}

void sh_line(const char *label, const char *fmt, ...) {
    printf("  %-*s ", SH_LABEL, label);
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

void sh_hint(const char *fmt, ...) {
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
    return expert;
}

// ---- built-in commands ----

static void cmd_help(int argc, char **argv, char *raw);
static void cmd_expert(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    expert = true;
    printf("expert mode: developer commands on ('user' goes back)\n");
}
static void cmd_user(int argc, char **argv, char *raw) {
    (void)argc, (void)argv, (void)raw;
    expert = false;
}
static void cmd_color(int argc, char **argv, char *raw) {
    (void)raw;
    if (argc == 1 && (sh_is(argv[0], "on") || sh_is(argv[0], "off"))) {
        color = sh_is(argv[0], "on");
    } else if (argc) {
        sh_usage("color");
        return;
    }
    printf("colours %s%s%s\n", sh_green(), color ? "on" : "off", sh_off());
}
static void cmd_echo(int argc, char **argv, char *raw) {      // tools/zrd.py switches it off for its line protocol
    (void)raw;
    echo = !(argc && sh_is(argv[0], "off"));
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

void shell_init(const sh_cmd_t *cmds, size_t n, const sh_group_t *groups, size_t ng, void (*banner)(void)) {
    user_cmds = cmds;
    n_user_cmds = n;
    user_groups = groups;
    n_user_groups = ng;
    banner_fn = banner;
    stdio_set_driver_enabled(&stdio_usb, false);     // the console output through out_chars() above
    stdio_set_driver_enabled(&shell_stdio, true);
}

// ---- the table ----

static int level(const sh_cmd_t *c) { return c->flags & 0x0F; }
static bool allowed(const sh_cmd_t *c) { return level(c) != SH_EXPERT || expert; }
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
        if (group_shown(group_at(i), !expert)) col_fit(group_at(i)->name, "");
    }
    printf("Commands:\n");
    for (size_t i = 0; i < n_groups(); i++) {
        if (group_shown(group_at(i), true)) print_entry(group_at(i)->name, "", group_at(i)->help);
    }
    if (expert) {
        printf("Developer commands:\n");
        for (size_t i = 0; i < n_groups(); i++) {
            const sh_group_t *g = group_at(i);
            if (group_shown(g, false) && !group_shown(g, true)) print_entry(g->name, "", g->help);
        }
    }
    printf("%s'help <command>' or '<command> ?' for more, Tab completes, Ctrl+C clears the line.%s\n", sh_dim(),
           sh_off());
    if (!expert) printf("%s'expert' adds the developer commands.%s\n", sh_dim(), sh_off());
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
    if (echo && n == depth && !(c->flags & SH_ALIAS)) hint_more(c, tok, depth);
}

// ---- line editing ----

// ---- messages in the background ----
//
// The modules print whenever something happens ("[config] NTP: ...", "[zrd] ..."), mostly from the main loop
// while the prompt waits with a half-typed line. All console output therefore goes through this filter driver
// (in front of stdio_usb): output from outside shell_poll() first erases the prompt line, and the next
// shell_poll() draws the prompt and the line again below the message.

static bool busy;                       // inside shell_poll(): our own output (echo, a command)
static bool prompt_shown;               // the prompt and the line are on the screen
static bool hidden;                     // a background message erased them
static bool skip_nl, ended_nl;          // the message's own leading newline is not needed; did it end with one

static void out_chars(const char *buf, int len) {
    if (!busy && prompt_shown && !hidden && echo) {
        stdio_usb.out_chars("\r\x1b[K", 4);
        hidden = skip_nl = true;
    }
    if (hidden && skip_nl) {
        while (len && (*buf == '\r' || *buf == '\n')) {
            buf++;
            len--;
        }
        if (len) skip_nl = false;
    }
    if (len <= 0) return;
    if (hidden) ended_nl = buf[len - 1] == '\n';
    stdio_usb.out_chars(buf, len);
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

static void prompt(void) {
    printf("%s%sDPI%c%s ", sh_bold(), expert ? sh_red() : sh_cyan(), expert ? '#' : '>', sh_off());
    prompt_shown = true;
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
    printf("%.*s", (int)(len - from), line + from);
    printf("\x1b[K");
    left(cols(line + cur, len - cur));
}

static void redraw_all(void) {
    printf("\r");
    prompt();
    redraw_from(0);
}

static void insert(const char *s, size_t n) {
    if (len + n >= LINE_MAX) return;
    memmove(line + cur + n, line + cur, len - cur);
    memcpy(line + cur, s, n);
    len += n;
    size_t from = cur;
    cur += n;
    if (cur == len) printf("%.*s", (int)n, s);     // typing at the end: plain echo
    else redraw_from(from);
}

static void erase(size_t from, size_t to) {     // bytes [from, to), the cursor ends at from
    if (to <= from) return;
    left(cols(line + from, cur - from));
    memmove(line + from, line + to, len - to);
    len -= to - from;
    cur = from;
    redraw_from(cur);
}

static size_t prev_char(size_t i) {
    while (i > 0 && cont(line[--i])) {}
    return i;
}

static size_t next_char(size_t i) {
    if (i < len) i++;
    while (i < len && cont(line[i])) i++;
    return i;
}

static void set_line(const char *s) {
    left(cols(line, cur));
    snprintf(line, sizeof(line), "%s", s);
    len = cur = strlen(line);
    redraw_from(0);
}

static void history_add(void) {
    if (!len || len >= HIST_LEN) return;
    if (hist_n && !strcmp(hist[hist_n - 1], line)) return;
    if (hist_n == HIST_N) {
        memmove(hist[0], hist[1], sizeof(hist[0]) * (HIST_N - 1));
        hist_n--;
    }
    memcpy(hist[hist_n], line, len + 1);
    hist_n++;
}

static void history(int dir) {                  // +1 older, -1 newer
    int pos = hist_pos + dir;
    if (pos >= hist_n || pos < -1) return;
    if (hist_pos == -1) snprintf(hist_saved, sizeof(hist_saved), "%.*s", (int)len, line);
    hist_pos = pos;
    set_line(pos < 0 ? hist_saved : hist[hist_n - 1 - pos]);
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
    snprintf(copy, sizeof(copy), "%.*s", (int)cur, line);
    bool space = cur == 0 || line[cur - 1] == ' ';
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
        if (cur == len || line[cur] != ' ') insert(" ", 1);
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
    else if (fin == 'C' && cur < len) {
        printf("\x1b[C");
        cur = next_char(cur);
    } else if (fin == 'D' && cur > 0) {
        printf("\x1b[D");
        cur = prev_char(cur);
    } else if (fin == 'H' || (fin == '~' && (!strcmp(par, "1") || !strcmp(par, "7")))) {
        left(cols(line, cur));
        cur = 0;
    } else if (fin == 'F' || (fin == '~' && (!strcmp(par, "4") || !strcmp(par, "8")))) {
        printf("%.*s", (int)(len - cur), line + cur);
        cur = len;
    } else if (fin == '~' && !strcmp(par, "3")) {
        erase(cur, next_char(cur));
    }
    (void)kind;
}

static void enter(void) {
    prompt_shown = false;
    if (echo) printf("\n");
    line[len] = '\0';
    if (echo) history_add();
    hist_pos = -1;
    shell_execute(line);
    len = cur = 0;
    esc = 0;
    if (echo) prompt();
}

static void poll(void);

void shell_poll(void) {
    busy = true;
    if (hidden) {                       // a message came in the background: the prompt and the line again below it
        hidden = false;
        if (!ended_nl) printf("\n");
        redraw_all();
    }
    poll();
    busy = false;
}

static void poll(void) {
    static int last_c;
    static bool was_connected;

    // a terminal has just been opened: greet it, everyday mode, echo on for a human
    bool connected = stdio_usb_connected();
    if (!connected) prompt_shown = false;
    if (connected && !was_connected) {
        echo = true;
        expert = false;
        color = color_default;
        len = cur = 0;
        hist_pos = -1;
        if (banner_fn) banner_fn();
        prompt();
    }
    was_connected = connected;

    // take everything that is waiting, a long line from the PC should not need one main loop pass per character
    int c;
    while ((c = getchar_timeout_us(0)) != PICO_ERROR_TIMEOUT) {
        bool lf_after_cr = (c == '\n' && last_c == '\r');  // terminal sends CR LF: one Enter, not two
        last_c = c;
        if (lf_after_cr) continue;
        if (c == '\r' || c == '\n') {
            enter();
            return;                                         // one command per call
        }
        if (!echo) {                                        // a tool on the PC: no editing, keep every byte
            if (c >= ' ' && len < LINE_MAX - 1) line[len++] = (char)c;
            cur = len;
            continue;
        }
        if (esc == 1) {
            esc = (c == '[' || c == 'O') ? 2 : 0;
            esc_kind = (char)c;
            esc_n = 0;
            continue;
        }
        if (esc == 2) {
            if (c >= 0x40 && c <= 0x7E) {
                esc_par[esc_n] = 0;
                esc = 0;
                escape(esc_kind, esc_par, (char)c);
            } else if (esc_n < sizeof(esc_par) - 1) {
                esc_par[esc_n++] = (char)c;
            }
            continue;
        }
        if (utf_need) {                                     // the rest of a UTF-8 character
            if (!cont((char)c)) {
                utf_need = 0;
            } else {
                utf[utf_n++] = (char)c;
                if (--utf_need == 0) insert(utf, utf_n);
                continue;
            }
        }
        switch (c) {
        case 0x1B: esc = 1; break;
        case 0x01: left(cols(line, cur)); cur = 0; break;                                // Ctrl+A
        case 0x05: printf("%.*s", (int)(len - cur), line + cur); cur = len; break;       // Ctrl+E
        case 0x02: escape('[', "", 'D'); break;                                          // Ctrl+B
        case 0x06: escape('[', "", 'C'); break;                                          // Ctrl+F
        case 0x10: history(1); break;                                                    // Ctrl+P
        case 0x0E: history(-1); break;                                                   // Ctrl+N
        case 0x03:                                                                       // Ctrl+C
            printf("^C\n");
            len = cur = 0;
            hist_pos = -1;
            prompt();
            break;
        case 0x0C: printf("\x1b[2J\x1b[H"); redraw_all(); break;                         // Ctrl+L
        case 0x15: erase(0, cur); break;                                                 // Ctrl+U
        case 0x0B: erase(cur, len); break;                                               // Ctrl+K
        case 0x17: {                                                                     // Ctrl+W
            size_t i = cur;
            while (i > 0 && line[i - 1] == ' ') i--;
            while (i > 0 && line[i - 1] != ' ') i--;
            erase(i, cur);
            break;
        }
        case 0x04: erase(cur, next_char(cur)); break;                                    // Ctrl+D
        case '\t': key_tab(); break;
        case '\b':
        case 0x7F:
            if (cur == len && len > 0 && !cont(line[len - 1]) && (uint8_t)line[len - 1] < 0x80) {
                len = --cur;
                printf("\b \b");                                                         // plain, at the end
            } else if (cur > 0) {
                erase(prev_char(cur), cur);
            }
            break;
        case '?': {
            int quotes = 0;
            for (size_t i = 0; i < cur; i++) quotes += line[i] == '"';
            if (quotes & 1) insert("?", 1);                                              // inside "text"
            else key_help();
            break;
        }
        default:
            if (c >= 0xC0 && c < 0xF8) {                    // the first byte of a longer UTF-8 character
                utf[0] = (char)c;
                utf_n = 1;
                utf_need = c >= 0xF0 ? 3 : c >= 0xE0 ? 2 : 1;
            } else if (c >= ' ' && c < 0x7F) {
                char ch = (char)c;
                insert(&ch, 1);
            }
            break;
        }
    }
}
