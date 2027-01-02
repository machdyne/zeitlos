/*
 * posix -- what Tab completes (docs/posix.md, "Tab").
 *
 * This file decides what the word before the cursor can be -- a command,
 * a program, a directory, a file -- and finds the names; the line editor
 * does the rest (z_line_tab(), sw/common/zline.h): typing what the
 * matches share, and listing them when that adds nothing.
 *
 * It runs in the main loop, between keys, so another session's command
 * may be stopped half-way through a slice: nothing here may touch the
 * builtins' statics (glob_list and the rest). Everything is on main()'s
 * stack, which is not the command's 8 KB.
 *
 * No ports here, like sh.c. Tests: tests/run_main.c, section 9.
 */

#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "zeitlos.h"
#include "zfsapp.h"
#include "zline.h"
#include "zpaths.h"
#include "posix.h"

#define TAB_NAMES 1024          /* matches kept */
#define TAB_LIST  32768         /* one directory's entries, as full paths */

typedef struct {
    const char *name;
    bool dir;
} tab_name_t;

typedef struct {
    const char *typed;
    uint32_t len;
    bool fold;
    uint32_t n;
    tab_name_t names[TAB_NAMES];
    char apps[TAB_LIST], here[TAB_LIST];
    uint8_t types[TAB_NAMES];
} tab_found_t;

static tab_found_t *found;      /* px_tab()'s, while it runs */

static void add(tab_found_t *f, const char *name, bool dir) {
    if (f->n >= TAB_NAMES) return;
    if (f->fold ? strncasecmp(name, f->typed, f->len) : strncmp(name, f->typed, f->len)) return;
    f->names[f->n].name = name;
    f->names[f->n++].dir = dir;
}

/* What add_dir() takes from a directory. */
#define TAKE_ALL    0
#define TAKE_DIRS   1
#define TAKE_FILES  2
#define TAKE_RUN    3           /* programs, by looking at each one */

static void add_dir(tab_found_t *f, const char *path, char *buf, int take) {

    char abs[PX_PATH_MAX];
    uint32_t count = 0, truncated = 0;

    if (!px_resolve(path, abs, sizeof(abs)) ||
        !fs_list_into(abs, buf, TAB_LIST, f->types, TAB_NAMES, &count, &truncated)) return;

    const char *p = buf;
    for (uint32_t i = 0; i < count; i++, p += strlen(p) + 1) {
        const char *slash = strrchr(p, '/');
        const char *name = slash ? slash + 1 : p;
        bool dir = f->types[i] == Z_FS_TYPE_DIR;
        if (take == TAKE_DIRS ? !dir : take != TAKE_ALL && dir) continue;
        /* A name that starts with a '.' only if the '.' was typed, as
         * for a wildcard. */
        if (name[0] == '.' && !(f->len && f->typed[0] == '.')) continue;
        uint32_t n = f->n;
        add(f, name, dir);
        /* Last, and only for a name that matches: it reads the file. */
        if (take == TAKE_RUN && f->n > n && !z_exec_exists(p)) f->n = n;
    }
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const tab_name_t *)a)->name, ((const tab_name_t *)b)->name);
}

static void offer(z_tab_t *t) {
    for (uint32_t i = 0; i < found->n; i++) {
        const char *name = found->names[i].name;
        /* A builtin that is a program too, or a program here and
         * installed: once. */
        if (i && !strcmp(name, found->names[i - 1].name)) continue;
        /* Inside '...' there is no way to write a '. */
        if (t->end[0] == '\'' && strchr(name, '\'')) continue;
        z_tab_name(t, name, found->names[i].dir);
    }
}

void px_tab(z_line_t *line, const char *prompt, void (*put)(const char *s, uint32_t n)) {

    char word[Z_LINE_MAX + 1], cmd[16] = "", end[3] = " ";
    int n = 0;                  /* of word, quotes and backslashes removed */
    int nth = 0;                /* which word of its command it is */
    bool have = false;          /* is there a word at all */
    bool redir = false;         /* it follows a > or a < */
    char q = 0;                 /* the quote it is inside */

    /* The same rules as z_args_split() (sw/common/zargs.h), but up to
     * the cursor, and remembering where that leaves us. */
    for (uint32_t i = 0; i < line->pos; i++) {

        char c = line->buf[i], next = i + 1 < line->pos ? line->buf[i + 1] : 0;

        if (q) {
            if (c == q) { q = 0; continue; }
            if (q == '"' && c == '\\' && (next == '"' || next == '\\')) { c = next; i++; }
            word[n++] = c;
            continue;
        }

        if (c == '|' || (c == '&' && next == '&')) {
            if (c == '&') i++;
            n = nth = 0;
            have = redir = false;
            continue;
        }

        if (c == ' ' || c == '\t') {
            if (have) {
                word[n] = 0;
                if (!redir && nth++ == 0) {
                    strncpy(cmd, word, sizeof(cmd) - 1);
                    cmd[sizeof(cmd) - 1] = 0;
                }
                redir = false;
            }
            n = 0;
            have = false;
            continue;
        }

        if (!have && (c == '>' || c == '<')) { redir = true; continue; }

        have = true;
        if (c == '\'' || c == '"') { q = c; continue; }
        if (c == '\\') {
            if (!next) return;  /* half an escape */
            c = next;
            i++;
        }
        word[n++] = c;
    }
    word[n] = 0;

    tab_found_t f;
    f.n = 0;

    char *slash = strrchr(word, '/');
    bool first = nth == 0 && !redir;

    f.typed = slash ? slash + 1 : word;
    f.len = (uint32_t)strlen(f.typed);
    f.fold = true;

    if (!slash && !redir && (first || !strcmp(cmd, "which") || (!strcmp(cmd, "run") && nth == 1))) {

        /* A command: a builtin or a program, here or installed. Not
         * all of them, for an empty word: that is what `help` and `ls
         * /apps` are for. */
        if (!f.len) return;
        f.fold = false;
        const char *b;
        if (first || cmd[0] == 'w')
            for (int i = 0; (b = px_builtin_name(i)); i++) add(&f, b, false);
        add_dir(&f, Z_DIR_APPS, f.apps, TAKE_FILES);
        add_dir(&f, ".", f.here, TAKE_RUN);

    } else {

        bool dirs = !redir && nth && (!strcmp(cmd, "cd") || !strcmp(cmd, "rmdir"));
        const char *dir = ".";
        if (slash) {
            *slash = 0;
            dir = slash == word ? "/" : word;
        }
        add_dir(&f, dir, f.here, dirs ? TAKE_DIRS : TAKE_ALL);

    }

    qsort(f.names, f.n, sizeof(f.names[0]), by_name);

    z_tab_t t;
    memset(&t, 0, sizeof(t));
    t.line = line;
    t.typed = f.typed;
    t.len = f.len;
    t.fold = f.fold;
    t.esc = !q ? " \t'\"\\*?[|&<>" : q == '"' ? "\"\\" : NULL;
    if (q) { end[0] = q; end[1] = ' '; end[2] = 0; }
    t.end = end;
    t.prompt = prompt;
    t.names = offer;
    t.put = put;

    found = &f;
    z_line_tab(&t);
    found = NULL;
}
