/*
 * posix -- a Unix-shaped userland in one Zeitlos process.
 *
 * See docs/posix.md for what this is a phase of, and vfs.c's header
 * for what "POSIX" is and is not being claimed here.
 *
 * `term` reaches this the same way it reaches `repl`: it is a port
 * provider registered as `posix0`, so `port posix0` at a term prompt
 * connects to it. That needed no change to sw/common/zconnect.c --
 * the `port` target already takes any registered name -- and none to
 * `repl`, which keeps working exactly as before. The two coexist and
 * term's F11 bar picks between them.
 */

#ifndef POSIX_H
#define POSIX_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#define PX_PATH_MAX   256
#define PX_MAX_FD     12
#define PX_MAX_ARGS   24
#define PX_LINE_MAX   512

/* -- descriptors -- */

typedef enum {
    PX_FD_FREE = 0,
    PX_FD_TTY,          /* the port this shell is talking over */
    PX_FD_FILE
} px_fd_kind_t;

typedef struct {
    px_fd_kind_t kind;
    int handle;         /* zfsapp handle, for PX_FD_FILE */
    int owner;          /* the stage of a streaming pipe that opened it (0: none) */
} px_fd_t;

/* Who opens now: the running stage of a streaming pipe, 1 up, or 0.
 * px_close_all_files() closes only that one's (sh.c sets it). */
extern int px_fd_owner;

void px_fd_init(void);
px_fd_t *px_fd(int fd);
int px_open(const char *path, int write, char *err, int errlen);

/* Opens for writing, positioned at the end when `append` is set. A
 * separate entry point rather than a flag on px_open() because the two
 * use different underlying calls -- see its definition in vfs.c. */
int px_open_append(const char *path, int append, char *err, int errlen);
void px_close(int fd);
void px_close_all_files(void);

/* -- paths -- */

const char *px_getcwd(void);
bool px_resolve(const char *path, char *out, int cap);
bool px_chdir(const char *path, char *err, int errlen);

/*
 * -- output --
 *
 * Everything a command prints goes through this, and nothing calls
 * printf directly.
 *
 * The reason is that a command's output has three possible
 * destinations -- the port, a file, or nowhere -- and only the shell
 * knows which. A builtin that called printf would be writing to the
 * process's own UART, which is the kernel console and not the user's
 * terminal at all. That mistake is invisible on a desk with a serial
 * cable attached and total on a machine without one.
 */
typedef void (*px_out_fn)(void *ctx, const char *buf, int len);

typedef struct {
    px_out_fn   out;
    void       *ctx;
    int         status;         /* exit status of the last command */
    bool        want_exit;

    /* A child started by this command and not yet finished.
     *
     * The shell does NOT block on it -- this process serves up to four
     * terminal connections and blocking would stop serving all of
     * them. `px_exec_line()` returns with this set, main.c watches for
     * the exit as an ordinary event, and the rest of the line resumes
     * from `pending`.
     *
     * That is what makes `a && b` mean what it says: without it, `&&`
     * tested whether `a` STARTED. */
    /*
     * Standard input for a builtin: the output of the previous stage
     * of a pipeline, or NULL.
     *
     * A filter takes a file argument OR reads this, which is what
     * makes `wc x.c` and `cat x.c | wc` the same code. It is a plain
     * buffer rather than a stream because a pipe between two builtins
     * runs them one after the other -- see px_exec_line().
     */
    const char *in;
    int         in_len;

    uint32_t    child_pid;
    char        pending[PX_LINE_MAX];   /* rest of the line, after the child */
    int         pending_join;           /* 0 none, 1 &&, 2 || */

    /*
     * Ctrl+C. A long-running builtin calls px_intr() between pieces of
     * work; that asks `poll` whether Ctrl+C has been pressed. On the
     * machine the command runs in a coroutine (job.c) and the main loop
     * reads the terminal meanwhile, so main.c's `poll` just reports the
     * flag the main loop set. Once seen, `intr` stays set for the rest
     * of the line: the builtin stops, the line is abandoned, the status
     * is 130. NULL `poll` (the default) means nothing can interrupt.
     */
    bool      (*poll)(void *ctx);
    bool        intr;

    /* job.c's: the line waiting to run, or the status to resume with */
    char        job_line[PX_LINE_MAX];
    bool        job_resume;
    int         job_status;
} px_shell_t;

/* True once Ctrl+C has been pressed during this line. Cheap enough to
 * call per entry, per line, per 4 KB: it is also where a command in a
 * coroutine hands back to the main loop once its slice is used
 * (px_job_tick()). */
bool px_intr(px_shell_t *sh);

/*
 * -- running commands (job.c, docs/posix.md "How a command runs") --
 *
 * One command at a time, in a coroutine on a stack of its own; the
 * others wait in order. The main loop calls px_job_step() whenever it
 * has nothing else to do.
 */
#define PX_JOB_NONE     0
#define PX_JOB_QUEUED   1
#define PX_JOB_RUNNING  2

#define PX_STEP_IDLE     0      /* nothing to run */
#define PX_STEP_RAN      1      /* ran a slice; more to do */
#define PX_STEP_BLOCKED  2      /* waiting for the terminal to take its output */
#define PX_STEP_DONE     3      /* *ended's command has finished */
#define PX_STEP_OVERFLOW 4      /* *ended's command ran off its stack: stopped, let go */
#define PX_STEP_OVERRUN  5      /* ... and wrote below it, into PX_JOB_SLACK */

/*
 * The coroutine's stack, from measurement (docs/posix.md, "The
 * command's stack"): on the machine's CPU (tests/stack_sim, under the
 * simulator) the deepest builtin is `find` over a deep tree at 3672
 * bytes -- diff, unzip, tar.gz, grep and sort all stay under 2.8 KB.
 * Twice that, rounded up, is 8 KB. PX_JOB_SLACK more lies below it,
 * filled and checked after every slice, so that an overrun is caught
 * before it reaches anything else (job.c).
 */
#define PX_JOB_STACK    (8 * 1024)
#define PX_JOB_SLACK    2048

/* `mem` is PX_JOB_STACK + PX_JOB_SLACK bytes (or any size above the
 * slack); `slice_ticks` how long a resume runs before px_intr() hands
 * back -- 0 hands back at every call, which the tests use. */
void px_job_init(void *mem, size_t bytes, uint32_t slice_ticks);
bool px_job_submit(px_shell_t *sh, const char *line);
bool px_job_submit_resume(px_shell_t *sh, int status);  /* px_resume(), after a child */
int  px_job_state(const px_shell_t *sh);
int  px_job_ahead(const px_shell_t *sh);    /* commands that run before it */
bool px_job_cancel(px_shell_t *sh);         /* a QUEUED command; true if it was */
bool px_job_pending(void);
px_shell_t *px_job_current(void);
int  px_job_step(px_shell_t **ended);
void px_job_tick(void);                     /* from px_intr() */
void px_job_yield(void);                    /* the command hands back to the main loop now */
void px_job_release(void);                  /* lets go of every px_malloc() and open file */
bool px_job_wait(void);                     /* from the output path: false outside a command */
size_t px_job_stack_size(void);
size_t px_job_stack_last(void);
size_t px_job_stack_peak(void);

/* Memory a command holds, let go of if the command is stopped without
 * unwinding (it ran off its stack). */
void *px_malloc(size_t n);
void *px_calloc(size_t n, size_t size);
void px_free(void *p);
int  px_alloc_count(void);

/* The shell's own state after a command that never unwound: no
 * redirection, no pipe, no descriptors, the inflate window free. */
void px_shell_abandon(void);
void px_tools_abandon(void);

/* Builtins in tools.c (docs/posix.md, "find, diff, unzip, tar"). */
void px_bi_find(px_shell_t *sh, int argc, char **argv);
void px_bi_diff(px_shell_t *sh, int argc, char **argv);
void px_bi_unzip(px_shell_t *sh, int argc, char **argv);
void px_bi_tar(px_shell_t *sh, int argc, char **argv);

/* sed, tr, cut, tee, cmp, xxd and date: text.c (docs/posix.md, "Text
 * tools"). sed's regular expressions: rx.c. */
void px_bi_sed(px_shell_t *sh, int argc, char **argv);
void px_bi_tr(px_shell_t *sh, int argc, char **argv);
void px_bi_cut(px_shell_t *sh, int argc, char **argv);
void px_bi_tee(px_shell_t *sh, int argc, char **argv);
void px_bi_cmp(px_shell_t *sh, int argc, char **argv);
void px_bi_xxd(px_shell_t *sh, int argc, char **argv);
void px_bi_date(px_shell_t *sh, int argc, char **argv);
void px_bi_grep(px_shell_t *sh, int argc, char **argv);
void px_bi_seq(px_shell_t *sh, int argc, char **argv);
void px_bi_rev(px_shell_t *sh, int argc, char **argv);
void px_bi_basename(px_shell_t *sh, int argc, char **argv);
void px_bi_dirname(px_shell_t *sh, int argc, char **argv);

/* The i-th builtin's name, NULL past the last. */
const char *px_builtin_name(int i);

/* Tab was pressed: completes the word before the line's cursor, or lists
 * what it could be (tab.c, docs/posix.md "Tab"). `put` takes the echo. */
struct z_line;
void px_tab(struct z_line *line, const char *prompt, void (*put)(const char *s, uint32_t n));

/* A builtin, by its words, for find -exec (sh.c). True if it succeeded. */
bool px_run_builtin(px_shell_t *sh, int argc, char **argv);

/* Bytes to where the command's output goes, as px_puts() but with a
 * length: a NUL is a byte like any other. */
void px_write(px_shell_t *sh, const char *s, int len);

/* A file's lines, or the previous stage's (path NULL), one call each
 * with the newline gone. *cut is set if a line was longer than
 * PX_LINE_MAX and was cut. False if the file cannot be opened. */
/*
 * -- streaming pipes (sh.c, docs/posix.md "Pipes") --
 *
 * A builtin's input -- the stage before it, or `< file` -- a piece at a
 * time: px_in_next() gives the next piece (valid until the next call)
 * and its length, 0 at the end. In a streaming pipe that runs the stage
 * before until it has written something. px_has_input(): is there any
 * (a stage of a pipe, or `<`), as opposed to none at all.
 */
int  px_in_next(px_shell_t *sh, const char **p);
bool px_has_input(px_shell_t *sh);

/* The running stage's 1 KB chunk buffer, for text.c's readers: a stage
 * can hand over in the middle of one. */
char *px_stage_chunk_buf(void);

/* Each stage but the last runs in a coroutine of its own: its stack,
 * its pipe and its buffers. main.c hands px_pipes_init() room for
 * PX_PIPE_STAGES - 1 of them, on its own stack (the coroutines call
 * malloc: zco.h, "where the stack lives"); without it a pipe is held
 * whole between stages, as before (CAP_MAX). */
#define PX_PIPE_STAGES  8
#define PX_PIPE_BUF     4096
#ifdef PX_HOST_TEST
#define PX_STAGE_STACK  (128 * 1024)    /* the build machine's libc wants more */
#else
#define PX_STAGE_STACK  (8 * 1024)      /* as PX_JOB_STACK: the same builtins */
#endif
#define PX_STAGE_MEM    (PX_STAGE_STACK + PX_PIPE_BUF + (2 * PX_LINE_MAX + 16) + 4096 + \
                         2 * PX_LINE_MAX + 2 * 1024)
#define PX_PIPES_MEM    ((PX_PIPE_STAGES - 1) * PX_STAGE_MEM)
typedef struct px_stage px_stage_t;
void px_pipes_init(void *mem, size_t bytes);
void px_stage_tick(void);       /* job.c: a stage's slice is used */
size_t px_pipe_stack_last(void); /* the most of its stack a stage of the last pipe used */

typedef void (*px_line_fn)(px_shell_t *sh, const char *line, int len, void *ctx);
bool px_feed_lines(px_shell_t *sh, const char *path, px_line_fn fn, void *ctx, bool *cut);
/* From a px_line_fn: it has what it wants (head's N lines, grep -q's
 * match); feeding stops, and a pipe's writer with it. */
void px_feed_enough(void);
bool px_feed_is_enough(void);
void px_feed_begin(void);       /* text.c's readers: a new feed */

/* The clock, for `date`: UTC seconds (false if it has not been set),
 * and system.rtc.timezone (false if there is none). clock.c on the
 * machine, tests/host_fs.c on the host. */
bool px_clock_now(uint32_t *utc);
bool px_clock_zone(char *out, int cap);
/* cp -r SRC DST (dst NULL: rm -r SRC), on sw/common/zwalk.c */
void px_tree_op(px_shell_t *sh, const char *what, const char *src, const char *dst);

void px_puts(px_shell_t *sh, const char *s);
void px_printf(px_shell_t *sh, const char *fmt, ...);

/* Runs one command line. Everything else in this app exists to call
 * this: it takes a line and produces output, with no reference to
 * ports, messages or windows -- which is what makes it testable off
 * the device. See tests/. */
void px_exec_line(px_shell_t *sh, char *line);

/* Continues a line whose command started a child, once that child has
 * exited. `status` becomes the shell's, so `&&` and `||` test what the
 * child actually did. */
void px_resume(px_shell_t *sh, int status);

/* Hands the terminal to `provider` and back again.
 *
 * Implemented in main.c because it needs the port's peer pid, and
 * declared here because sh.c has to know the concept exists -- a
 * session whose terminal is away must not be prompted or written to.
 */
void px_tty_handoff(void *conn, const char *provider);
void px_tty_return(void *conn);

/* `port NAME`: tells this session's terminal to connect to another
 * port instead -- repl's `port`, through the same zconnect helpers.
 * The terminal then disconnects from posix, which ends the session.
 * False, with the reason in `err`, if it cannot even be asked.
 * Implemented in main.c for the same reason as the handoff above. */
bool px_switch_port(void *conn, const char *name, char *err, uint32_t cap);

void px_shell_init(px_shell_t *sh, px_out_fn out, void *ctx);

/*
 * The connection whose command is currently running.
 *
 * Set by main.c before px_exec_line() and read by main.c when a child
 * opens an output connection back -- see PX_STDOUT_TAG below. It lives
 * here rather than in main.c's statics because the shell is what
 * defines "currently running", even though only main.c uses the value.
 */
extern void *px_current_conn;

/*
 * The connect argument a child sends to say "this connection is my
 * stdout, not a terminal session".
 *
 * A spawned program's output would otherwise go to the kernel console
 * -- it is a separate process, its printf goes through _write() to the
 * UART, and the shell writes to a zport connection. Nothing joins them
 * unless the child asks.
 *
 * A distinct connect argument rather than a separate message subject:
 * z_port_connect_arg() already carries one (sw/common/zport.h, added
 * for net's telnet provider, which likewise has to know something
 * before it can decide whether to accept). Reusing it means no new
 * protocol and no change to zport.
 */
#define PX_STDOUT_TAG "stdout"

/*
 * The connect argument a child sends to ask for the TERMINAL.
 *
 * Sent as `"tty:<name>"`, where `<name>` is the provider name the child
 * registered with z_pid_register() -- "vi0", say. posix then tells the
 * term window on the other end of the session to go and connect there
 * instead (Z_TERM_SET_PORT, via z_conn_handoff()), and tells it to come
 * back here when the child exits.
 *
 * -- Why the child asks, rather than posix deciding --
 *
 * posix could keep a list of programs that want a full screen. It would
 * be wrong twice over: a list in the shell has to be edited for every
 * new program, and it has to be consulted BEFORE the child has started,
 * which is before the child has registered a name for term to find.
 *
 * Asking inverts both problems. The child asks only once it is running
 * and registered, so there is no race; and a program that does not ask
 * behaves exactly as it does today, which is the right default for
 * something that knows nothing about us.
 *
 * -- Why the name is in the argument --
 *
 * z_conn_handoff() carries a provider NAME and term resolves it through
 * the pid registry (sw/common/zconnect.c). The connect argument is
 * already a free-form string, so passing the name in it needs no change
 * to zport, zconnect, zterm or term -- which is the whole reason this
 * shape was chosen over adding a pid form to the handoff message.
 */
#define PX_TTY_TAG "tty:"

#endif
