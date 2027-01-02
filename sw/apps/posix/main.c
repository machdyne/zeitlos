/*
 * posix -- the port provider.
 *
 * Everything this file does is plumbing: accept connections, turn
 * incoming bytes into lines, hand each line to px_exec_line() and send
 * whatever comes back. The shell itself (sh.c) has no idea any of this
 * exists, which is what lets it be tested without a machine.
 *
 * Modelled on sw/apps/repl/repl.c, which is the reference
 * implementation of this protocol, and deliberately simpler than it:
 * no Scheme, no editor bridge, no pager. See docs/ports.md.
 */

#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>

#include "../../common/zeitlos.h"
#include "../../common/zport.h"
#include "../../common/zline.h"
#include "../../common/zsoc.h"      /* Z_TICK_HZ, for the idle wait */
#include "../../common/zobj.h"      /* Z_STR, for the connect argument */
#include "../../common/zproc.h"     /* Z_PROC_STATE_*, for the child watcher */
#include "../../common/zconnect.h"   /* z_conn_handoff() -- the terminal handoff */
#include "posix.h"

/* Same ceiling and the same reasoning as repl's: small on purpose, and
 * a refused fifth connection is a clean visible failure rather than a
 * crash. Two terminals into one shell is the realistic case; four is
 * already generous. */
#define PX_MAX_CONNS 4

typedef struct {
    z_port_t    port;
    z_line_t    line;

    /* Set while a command from this connection has a child running.
     * The shell state is kept per connection because two terminals can
     * each be waiting on their own child. */
    px_shell_t  sh;
    bool        waiting;

    /* A SINK is a child process's stdout, not a terminal session.
     * Bytes arriving on it are relayed to `owner` and never fed to the
     * line editor -- a compiler's diagnostics are not shell commands,
     * and treating them as such would be both wrong and funny. */
    bool        is_sink;
    void       *owner;      /* px_conn_t *, of the session that spawned it */

    /* The terminal has been handed to a child (5.2). While this is set
     * the term window on the other end is talking to somebody else, so
     * nothing may be written here and no prompt may be printed -- the
     * bytes would arrive at a screen this shell no longer owns.
     *
     * The port is CLOSED while this is set. term disconnects from us
     * before connecting to the child -- that is what handing over
     * means -- so `port.connected` is false and `port.peer_pid` is
     * gone. Everything needed to get the terminal back has to be kept
     * here instead, and the slot has to survive a close that would
     * otherwise free it. */
    bool        tty_away;
    /* `port NAME` has asked the terminal to go elsewhere: no prompt,
     * the session ends when it disconnects -- or, if it has not within
     * switch_deadline, the prompt comes back. */
    bool        switching;
    uint32_t    switch_deadline;
    uint32_t    tty_term_pid;   /* who to call back; port.peer_pid is gone */

    /* The child exited while the terminal was away, so its status is
     * waiting for term to come back before the line can continue. */
    bool        resume_pending;
    int         resume_status;

    /* While its command runs or waits its turn (job.c): Ctrl+C seen
     * (busy_input()), and what was typed meanwhile -- given to the line
     * editor once the prompt is back, as typeahead always was. */
    bool        intr;
    char        ahead[64];
    uint32_t    ahead_len;

    /* Output not yet sent: see "Output batching" below. One per
     * session, so that one terminal that is slow to take its output
     * never holds up -- or receives -- another's. */
    char        out[4096];
    uint32_t    out_len;
} px_conn_t;

static px_conn_t conns[PX_MAX_CONNS];

/* One history across every connection, like repl's: recalling in one
 * terminal a command typed in another is the behaviour people expect,
 * not a compromise. */
static z_line_hist_t line_history;

/* The name this shell registered, so it can tell a term window to come
 * back to it. Module scope because px_tty_return() needs it and main()
 * is not the only place it is read. */
static char instance_name[24] = "posix";

/*
 * Tells the term window on the far end of `conn` to go and connect to
 * `provider` instead -- Z_TERM_SET_PORT, through zconnect's helper.
 *
 * `provider` NULL means "come back to me", which is how a session is
 * recovered when the child exits.
 *
 * Fire and forget: there is no reply. If the provider name does not
 * resolve, term reports that itself and F12 disconnects it to the panel,
 * which is the escape hatch that already exists for a telnet session
 * to a host that stops answering.
 */
static void tty_tell(uint32_t term_pid, const char *provider) {

    z_conn_target_t t;

    if (!term_pid || !provider) return;

    memset(&t, 0, sizeof(t));
    t.kind = Z_CONN_PORT;
    snprintf(t.provider, sizeof(t.provider), "%s", provider);
    t.arg = z_obj_none();
    snprintf(t.detail, sizeof(t.detail), "%s", provider);

    z_conn_handoff(term_pid, &t);

}

void px_tty_handoff(void *conn, const char *provider) {

    px_conn_t *c = (px_conn_t *)conn;

    if (!c || !c->port.connected || !c->port.peer_pid) return;

    /* Remembered BEFORE the handoff, because term closes its
     * connection to us as soon as it acts on the message and
     * port.peer_pid goes with it. */
    c->tty_term_pid = c->port.peer_pid;
    c->tty_away = true;

    tty_tell(c->tty_term_pid, provider);

}

/*
 * Asks term to come back.
 *
 * This does NOT clear tty_away -- term has to actually arrive first,
 * and it arrives as a fresh Z_PORT_CONNECT. handle_connect() matches
 * it back to this slot by pid and clears the flag there.
 */
void px_tty_return(void *conn) {

    px_conn_t *c = (px_conn_t *)conn;

    if (!c || !c->tty_away || !c->tty_term_pid) {
        printf("posix: cannot return the terminal (away=%d pid=%lu)\n",
               c ? (int)c->tty_away : -1,
               c ? (unsigned long)c->tty_term_pid : 0);
        return;
    }

    tty_tell(c->tty_term_pid, instance_name);

}

static const char *BANNER =
    "posix -- a Unix-shaped shell for Zeitlos\r\n"
    "type 'help' for the builtins; anything else runs as a program\r\n"
    "F12 disconnects\r\n";

static const char *PROMPT = "$ ";

/*
 * -- Output batching --
 *
 * Bytes are accumulated and sent as few messages as possible rather
 * than one per write.
 *
 * Not an optimisation. z_port_send() refuses once
 * Z_PORT_MAX_PENDING_SENDS (8) messages are unacked (zport.h), and a
 * command like `cat` produces output far faster than this loop returns
 * to read acks -- so an unbatched `cat` of anything longer than eight
 * writes would have its TAIL SILENTLY DROPPED. repl hit exactly this
 * with paste echo, nine characters in and one missing; the note is in
 * repl.c and it is the reason this was written batched from the start.
 *
 * 4KB a session, not 1KB. A child's output arrives as a burst -- `zcc`
 * with no arguments prints its whole usage text in one go -- and this
 * buffer is what absorbs it while the far end acks. 1KB did not, and
 * the excess was dropped outright.
 *
 * One buffer per session. There used to be one for the process, handed
 * from session to session -- which was safe only because nothing else
 * ran while a command printed. Now another session's echo arrives
 * between two slices of a `find`, and with a shared buffer it would
 * either have to drop the find's unsent bytes or send them to the wrong
 * terminal.
 */
#define OUT_BATCH ((uint32_t)sizeof(((px_conn_t *)0)->out))

static uint32_t out_dropped;

/*
 * Tries to send what is batched. Returns false and KEEPS the bytes if
 * the far end is not ready.
 *
 * The old version dropped on the first refusal, and that is what
 * `posix: z_port_send failed (44 bytes)` was: z_port_send() refuses
 * past Z_PORT_MAX_PENDING_SENDS (8) unacked messages, and this loop
 * only drains its mailbox every Z_TICK_HZ/10 -- so a child producing
 * fifteen lines in a burst overran it long before any ack was read,
 * and the tail of its output simply vanished.
 *
 * Never reads the mailbox: the acks are read by the main loop, which a
 * command waiting for room hands back to (conn_out()).
 */
static bool out_flush(px_conn_t *c) {

    if (!c->out_len) return true;
    if (!c->port.connected) { c->out_len = 0; return true; }

    if (z_port_send(&c->port, c->out, c->out_len) != Z_OK)
        return false;

    c->out_len = 0;
    return true;

}

static void flush_all(void) {
    for (int i = 0; i < PX_MAX_CONNS; i++) out_flush(&conns[i]);
}

/* The batch is full and the far end has not acked yet. Inside this
 * session's own command (job.c): hand back to the main loop, which
 * reads the acks and serves everybody else, and try again when resumed
 * -- for up to two seconds, past which a terminal is not reading and
 * the old rule (drop, and count it) applies. Anywhere else -- echo, a
 * child's output relayed by the main loop -- there is nobody to wait
 * for: false, dropped. False on Ctrl+C and on a session that has gone. */
static bool wait_room(px_conn_t *c) {

    uint32_t start = z_uptime_ticks();

    if (px_job_current() != &c->sh) return false;
    for (;;) {
        if (c->intr || !c->port.connected) return false;
        if (z_uptime_ticks() - start >= 2u * Z_TICK_HZ) return false;
        if (!px_job_wait()) return false;
        if (out_flush(c)) return true;
    }
}

static void conn_out(void *ctx, const char *buf, int len) {

    px_conn_t *c = (px_conn_t *)ctx;

    /* Dropped, not queued. The term window is connected to somebody
     * else; these bytes have nowhere to go, and holding them would
     * mean replaying a compiler's output over an editor's screen the
     * moment the editor exits. */
    if (c->tty_away) return;

    /* A session that has gone, whose command is still unwinding. */
    if (!c->port.connected) return;

    while (len > 0) {

        uint32_t room = OUT_BATCH - c->out_len;

        if (!room) {
            /* Full and the far end will not take it. Dropping the NEW
             * bytes rather than the buffered ones keeps the output in
             * order -- a truncated tail is readable, an interleaved
             * middle is not. Counted so it can be reported once rather
             * than per chunk.
             *
             * Unless this session's own command is producing it: then
             * it waits for the far end's acks (wait_room()), so a
             * `find /` prints all of itself instead of its first 36 KB
             * -- and, being a coroutine, waits without holding up
             * anybody else. */
            if (!out_flush(c) && !wait_room(c)) {
                if (!c->intr && c->port.connected) out_dropped += (uint32_t)len;
                return;
            }
            room = OUT_BATCH - c->out_len;
        }

        uint32_t take = ((uint32_t)len < room) ? (uint32_t)len : room;
        memcpy(c->out + c->out_len, buf, take);
        c->out_len += take;
        buf += take;
        len -= (int)take;
    }
}

/* ------------------------------------------------------------------ */
/* While a command runs                                                 */

/*
 * A command runs in a coroutine (job.c), and this loop goes on reading
 * every message while it does -- so a Ctrl+C from its terminal arrives
 * here, as ordinary DATA, and sets the session's flag. The builtin sees
 * it at its next px_intr(), through this:
 */
static bool conn_poll(void *ctx) {
    return ((px_conn_t *)ctx)->intr;
}

/* Typed into a session whose command is running or waiting its turn.
 * 0x03 is Ctrl+C: a running command is told (above) and unwinds; a
 * waiting one is simply taken out of the queue. Anything else typed is
 * kept as typeahead, up to `ahead`, for the prompt that comes back; and
 * anything after a Ctrl+C is dropped, as a terminal flushes input on an
 * interrupt. */
static void prompt(px_conn_t *c);

static void busy_input(px_conn_t *c, const uint8_t *data, uint32_t len) {

    for (uint32_t i = 0; data && i < len && !c->intr; i++) {
        if (data[i] != 0x03) {
            if (c->ahead_len < sizeof(c->ahead)) c->ahead[c->ahead_len++] = (char)data[i];
            continue;
        }
        c->ahead_len = 0;
        if (px_job_cancel(&c->sh)) {
            /* Never started: nothing to unwind. As if it had been
             * stopped at once. */
            conn_out(c, "^C\r\n", 4);
            c->sh.status = 130;
            prompt(c);
            return;
        }
        c->intr = true;
    }
}

/* Runs a line, or continues one after its child (line NULL): into the
 * queue, to run when it is its turn -- at once, usually. A session
 * whose command has to wait for another session's is told so. */
static void submit(px_conn_t *c, const char *line, int status) {

    c->intr = false;
    if (line) px_job_submit(&c->sh, line);
    else px_job_submit_resume(&c->sh, status);

    if (px_job_ahead(&c->sh)) {
        static const char note[] =
            "(waiting for a command in another session -- Ctrl+C cancels)\r\n";
        conn_out(c, note, (int)sizeof(note) - 1);
    }
}

/* Is this session's command running or waiting its turn? */
static bool busy(const px_conn_t *c) {
    return px_job_state(&c->sh) != PX_JOB_NONE;
}

/* A session ending while its command runs or waits: a waiting one is
 * dropped, a running one is told to stop as if by Ctrl+C -- and its
 * slot stays taken until it has unwound (handle_connect()), its output
 * going nowhere (conn_out()). */
static void stop_command(px_conn_t *c) {
    c->ahead_len = 0;
    if (!px_job_cancel(&c->sh) && busy(c)) c->intr = true;
}

/* ------------------------------------------------------------------ */

/* Forward: handle_connect() needs it to finish a line that was waiting
 * on a child which had the terminal, and it is defined with the rest of
 * the line machinery below. */
static void finish_line(px_conn_t *c);

/* By sender AND tag: a tag alone matches whatever a dead peer's pid
 * is now running as (z_port_reject_stranger(), zport.h). */
static px_conn_t *find_conn(const z_msg_t *msg) {
    if (msg->tag < 1 || msg->tag > PX_MAX_CONNS) return 0;
    px_conn_t *c = &conns[msg->tag - 1];
    return (c->port.connected && c->port.peer_pid == msg->from) ? c : 0;
}

static void prompt(px_conn_t *c) {
    conn_out(c, PROMPT, (int)strlen(PROMPT));
    out_flush(c);
}

static void handle_connect(const z_msg_t *msg) {

    /* A shell: never for a session nobody logged in (zport.h, "Who is
     * connecting"; docs/netserve.md, "noauth"). Before anything else --
     * the handoff paths below included. */
    if (z_port_refuse_unauthenticated(msg, "posix")) return;

    /* A free slot is one with no port AND no session behind it.
     *
     * `port.connected` alone is not enough: a session whose terminal
     * has been handed to a child (5.2) has closed its port -- term
     * disconnects before connecting to the child -- and is still very
     * much alive, holding the shell state, the pending line, the
     * child it is waiting on and the pid to call the terminal back
     * from. Handing that slot to the next connection destroys all of
     * it, and the terminal has nowhere to return to.
     *
     * Nor is a slot free while the command of a session that has gone
     * is still unwinding: the command is using its shell state. */
    int slot;
    for (slot = 0; slot < PX_MAX_CONNS; slot++)
        if (!conns[slot].port.connected && !conns[slot].tty_away && !busy(&conns[slot])) break;

    if (slot == PX_MAX_CONNS) {
        z_port_refuse(msg, "posix: too many connections");
        return;
    }

    /* A child asking for something, rather than a terminal asking for
     * a session. Two forms, both carried in the connect argument:
     * PX_STDOUT_TAG to route its output here, PX_TTY_TAG to ask for
     * the terminal itself. See posix.h for why the child asks. */
    bool sink = false;
    const char *tty_name = NULL;

    if (msg->obj.type == Z_STR && msg->obj.val.str) {
        const char *a = msg->obj.val.str;
        if (!strcmp(a, PX_STDOUT_TAG)) sink = true;
        else if (!strncmp(a, PX_TTY_TAG, strlen(PX_TTY_TAG)))
            tty_name = a + strlen(PX_TTY_TAG);
    }

    /* Term coming BACK from a handoff, rather than a new session.
     *
     * It arrives as an ordinary CONNECT because that is what it is --
     * term was told to connect to us and did. Matched by pid to the
     * slot that gave its terminal away, so the session continues with
     * its shell state, its pending line and the exit status of the
     * child that had it. A fresh slot would mean a banner and a lost
     * command line. */
    for (int i = 0; i < PX_MAX_CONNS; i++) {

        px_conn_t *c = &conns[i];

        if (!c->tty_away || c->tty_term_pid != msg->from) continue;

        printf("posix: term %lu came back to slot %d\n",
               (unsigned long)msg->from, i);

        z_port_accept(&c->port, msg, (uint32_t)(i + 1));
        c->tty_away = false;
        c->tty_term_pid = 0;

        z_line_reset(&c->line);

        if (c->resume_pending) {
            /* The rest of the line, as a command of its own; it prompts
             * when it ends (job_ended()). */
            c->resume_pending = false;
            submit(c, NULL, c->resume_status);
            return;
        }

        finish_line(c);
        return;
    }

    if (tty_name && *tty_name) {

        /* ACCEPTED and then closed, not refused.
         *
         * Refusing was the first version and it says the wrong thing:
         * the request succeeded. A child that reads REFUSED has no way
         * to tell "posix is not there" from "posix did what you asked",
         * and the two want opposite responses -- fall back to the
         * console, or start drawing.
         *
         * Accept-then-close gives it CONNECTED followed by CLOSE, which
         * reads as "acknowledged, and this channel is done". The child's
         * real conversation is with the term window, which is about to
         * be pointed at it.
         *
         * The session it belongs to is the one waiting for it, by pid,
         * as for a sink below -- not px_current_conn, which by now may
         * be another session's command, run while this one waits. */
        px_conn_t *owner = NULL;
        for (int i = 0; i < PX_MAX_CONNS; i++)
            if (conns[i].waiting && !conns[i].is_sink && conns[i].sh.child_pid == msg->from)
                owner = &conns[i];

        z_port_accept(&conns[slot].port, msg, (uint32_t)(slot + 1));
        conns[slot].is_sink = false;
        conns[slot].owner = NULL;

        if (owner && owner->port.connected && !owner->tty_away)
            px_tty_handoff(owner, tty_name);

        z_port_close(&conns[slot].port);
        return;
    }

    /* A sink belongs to the session whose running command IS the
     * program asking -- matched by pid, not "whichever session ran
     * something last". px_current_conn is never cleared, so binding to
     * it sent the output of a program started from the kernel console
     * (`run update ...`) into whatever term window had last typed a
     * command, or dropped it.
     *
     * Not one of ours: REFUSED, so the program falls back to the
     * console, which is where the person who started it is looking.
     * Every program that asks (zcc, zfpga, i2c, convert, sechs, zlink,
     * fed, update) treats a failed connect that way. */
    px_conn_t *sink_owner = NULL;
    if (sink) {
        for (int i = 0; i < PX_MAX_CONNS; i++)
            if (conns[i].port.connected && !conns[i].is_sink &&
                conns[i].sh.child_pid == msg->from) {
                sink_owner = &conns[i];
                break;
            }
        if (!sink_owner) {
            printf("posix: stdout sink from pid %lu refused: not a "
                   "command of any session\n", (unsigned long)msg->from);
            z_port_refuse(msg, "not started by this shell");
            return;
        }
    }

    z_port_accept(&conns[slot].port, msg, (uint32_t)(slot + 1));

    conns[slot].is_sink = sink;
    conns[slot].owner = NULL;
    conns[slot].switching = false;
    conns[slot].ahead_len = 0;
    conns[slot].intr = false;
    conns[slot].out_len = 0;
    /* Whatever the slot's last session left: a child it was waiting
     * for when it went is no business of this one. */
    conns[slot].waiting = false;
    conns[slot].resume_pending = false;
    conns[slot].sh.child_pid = 0;

    if (sink) {
        /* Bound to the session running it (found above). */
        conns[slot].owner = sink_owner;
        /* To the console, not to the terminal: this is about whether
         * the terminal routing works, so sending it through the thing
         * being diagnosed would tell us nothing. */
        printf("posix: stdout sink from pid %lu as conn %d, for session %d\n",
               (unsigned long)msg->from, slot + 1,
               (int)(sink_owner - conns) + 1);
        return;                 /* no banner, no prompt: not a session */
    }

    z_line_reset(&conns[slot].line);
    z_line_set_history(&conns[slot].line, &line_history);
    /* One line, always; the width is for Tab, which draws it again. */
    z_line_set_multiline(&conns[slot].line, NULL, NULL, (uint32_t)strlen(PROMPT), NULL);

    conn_out(&conns[slot], BANNER, (int)strlen(BANNER));
    prompt(&conns[slot]);
}

static void handle_close(const z_msg_t *msg) {
    px_conn_t *c = find_conn(msg);
    if (!c) return;

    /* A session whose terminal has been handed away closes as a matter
     * of course -- term disconnects from us before connecting to the
     * child. That is the handoff working, not the session ending, so
     * the slot keeps its shell state and waits for term to come back.
     *
     * Without this the session is torn down at the moment of handoff
     * and there is nothing left to return the terminal TO: the child
     * exits, the watcher finds no connected session, and the terminal
     * is left in local echo. Which is exactly what happened. */
    if (c->tty_away) {

        /*
         * Closed LOCALLY -- z_port_close() is not called, because it
         * SENDS a CLOSE to the peer and the peer has already left.
         *
         * This is the bug that made `vi` drop the terminal. term
         * disconnects from us to go to the child, we call
         * z_port_close(), and the CLOSE that generates arrives at term
         * AFTER it is connected to the child -- carrying our conn_id,
         * which is very likely the same number the child assigned.
         * Both are slot+1 of their own tables, and both are usually 1.
         * term sees a CLOSE with its current connection's tag and
         * drops to local echo.
         *
         * The same conn_id collision bit sw/apps/ttytest and
         * sw/apps/vi from the other side (docs/posix.md, 5.2), where
         * the fix was to filter incoming messages by SENDER. Here the
         * fix is not to send the message at all: there is nothing to
         * tell. term initiated this close and knows about it.
         */
        c->port.connected = false;
        return;
    }
    out_flush(c);
    c->out_len = 0;

    /* A sink closing used to re-prompt the session that ran the child,
     * as a proxy for "the child finished". That proxy is gone: the
     * main loop now watches the actual process (Z_SYS_PROC_STATUS) and
     * prompts from there, so a program that closes its output early --
     * or never opens one at all -- is handled the same way as one that
     * does. Closing a sink now closes a sink and nothing else. */
    if (c->is_sink) {
        c->is_sink = false;
        c->owner = NULL;
        z_port_close(&c->port);
        return;
    }

    stop_command(c);
    z_port_close(&c->port);
}

/* A session's peer exited or was killed without a CLOSE -- term closed
 * from its titlebar, say. The same ending as handle_close(), except
 * that nothing is SENT: there is nobody to send it to, and the pid may
 * soon be someone else's (docs/ports.md). Its unacked output is freed,
 * not waited for. A child still running carries on; its exit finds no
 * session to prompt, as after any other disconnect. */
static void peer_gone(px_conn_t *c) {
    printf("posix: session %d: its peer (pid %lu) is gone -- closed\n",
           (int)(c - conns) + 1, (unsigned long)c->port.peer_pid);
    c->out_len = 0;
    stop_command(c);
    z_port_forget(&c->port);
    c->is_sink = false;
    c->owner = NULL;
    c->tty_away = false;
}

/* About once a second (docs/ports.md, "A peer that died"). */
static void check_peers(void) {
    static uint32_t last;
    uint32_t now = z_uptime_ticks();
    if (now - last < Z_TICK_HZ) return;
    last = now;
    for (int i = 0; i < PX_MAX_CONNS; i++) {
        px_conn_t *c = &conns[i];
        if (c->switching && c->port.connected && (int32_t)(now - c->switch_deadline) >= 0) {
            /* term did not go (the port refused it, say): stay. */
            c->switching = false;
            conn_out(c, "port: the terminal did not switch\r\n", 36);
            prompt(c);
        }
        if (z_port_peer_gone(&c->port)) {
            peer_gone(c);
        } else if (c->tty_away && !c->port.connected && !z_port_pid_running(c->tty_term_pid)) {
            /* term went away to the child and died there: nobody will
             * come back, so the slot is no longer held for it. */
            printf("posix: session %d: its terminal (pid %lu) died while away -- released\n",
                   i + 1, (unsigned long)c->tty_term_pid);
            c->tty_away = false;
            c->resume_pending = false;
        }
    }
}

/* `port NAME` (sh.c): the terminal is asked to connect elsewhere, as
 * repl's `port` asks it -- z_conn_prepare() finds the port,
 * z_conn_handoff() tells term. term then disconnects from us, which
 * ends this session by the ordinary path; nothing is closed from here,
 * so no CLOSE of ours can race term's new connection (the conn_id
 * collision handle_close() describes). */
bool px_switch_port(void *conn, const char *name, char *err, uint32_t cap) {
    px_conn_t *c = conn;
    z_conn_target_t t;
    if (!c || !c->port.connected || c->is_sink) {
        snprintf(err, cap, "only from a terminal");
        return false;
    }
    if (!z_conn_prepare(Z_CONN_PORT, name, &t, err, cap)) return false;
    z_conn_handoff(c->port.peer_pid, &t);
    c->switching = true;
    c->switch_deadline = z_uptime_ticks() + 5u * Z_TICK_HZ;
    return true;
}

static void feed_bytes(px_conn_t *c, const uint8_t *data, uint32_t len);

/* Called when a command finishes, whether it ran a child or not. */
static void finish_line(px_conn_t *c) {

    out_flush(c);

    /* Leaving for another port: no prompt -- term is going. */
    if (c->switching) { c->ahead_len = 0; return; }

    if (c->sh.want_exit) {
        c->ahead_len = 0;
        conn_out(c, "bye\r\n", 5);
        out_flush(c);
        z_port_close(&c->port);
        return;
    }

    prompt(c);
}

/* What was typed while a command ran, as if typed now: before any newer
 * input (handle_data()), or from the main loop once nothing newer came. */
static void drain_ahead(px_conn_t *c) {
    uint8_t ahead[sizeof(c->ahead)];
    uint32_t n = c->ahead_len;
    if (!n || c->waiting || c->tty_away || !c->port.connected || busy(c)) return;
    memcpy(ahead, c->ahead, n);
    c->ahead_len = 0;
    feed_bytes(c, ahead, n);
    out_flush(c);
}

static void run_line(px_conn_t *c, char *line) {

    px_shell_init(&c->sh, conn_out, c);
    c->sh.poll = conn_poll;

    if (*line) z_line_history_add(&line_history, line);

    /* To job.c, which runs it when it is its turn and sets
     * px_current_conn, so that a child spawned by this command knows
     * where to send its output back to. job_ended() takes it from
     * there. */
    submit(c, line, 0);
}

/* A command has ended: run to its end, stopped by Ctrl+C, or cut off
 * because it ran off its stack (`how`, PX_STEP_*). */
static void job_ended(px_conn_t *c, int how) {

    bool gone = !c->port.connected && !c->tty_away;

    c->intr = false;

    if (how != PX_STEP_DONE) {
        char msg[160];
        int n = snprintf(msg, sizeof(msg),
            "posix: the command ran out of its %u KB stack and was stopped; "
            "its files are closed, half-written ones left as they are\r\n",
            (unsigned)(px_job_stack_size() / 1024));
        printf("posix: session %d: command overran its stack (%s)\n",
               (int)(c - conns) + 1, how == PX_STEP_OVERRUN ?
               "and wrote below it -- restart posix" : "contained");
        conn_out(c, msg, n);
        if (how == PX_STEP_OVERRUN) {
            static const char more[] = "posix: memory below it was written too -- restart posix\r\n";
            conn_out(c, more, (int)sizeof(more) - 1);
        }
        c->sh.child_pid = 0;
    }

    /* Its session went while it ran: nobody to prompt. A child it
     * started carries on unwatched, as after any other disconnect. */
    if (gone) {
        c->ahead_len = 0;
        c->sh.child_pid = 0;
        return;
    }

    if (c->sh.child_pid) {
        /* Do NOT prompt, and do not block. The main loop watches for
         * the exit; until then this connection simply has no prompt,
         * which is what a shell running a command looks like. */
        c->waiting = true;
        return;
    }

    finish_line(c);
}

static void handle_data(const z_msg_t *msg) {

    px_conn_t *c = find_conn(msg);

    if (!c) { z_port_reject_stranger(msg); return; }

    const uint8_t *data = (const uint8_t *)z_blob_data(&msg->obj);
    uint32_t len = z_blob_len(&msg->obj);

    /* A child's stdout: relay it verbatim to the session that started
     * the command, and do not let the line editor near it.
     *
     * -- Why this one acks LAST --
     *
     * A terminal is acked first, below, so that typing is never held
     * up by a slow command. A sink is the opposite case: it is a
     * PRODUCER, and the ack is the only backpressure there is.
     * z_port_send() on the child's side refuses past
     * Z_PORT_MAX_PENDING_SENDS (8) unacked messages, so withholding
     * the ack until the bytes are safely buffered makes the child wait
     * instead of overrunning us.
     *
     * The numbers line up deliberately: a child can have at most 8
     * messages in flight, `zcc` batches its output at 512 bytes a
     * message (OUT_BUF in sw/apps/zcc/port_dev.c), so 4KB is the most
     * that can arrive before it must wait -- and OUT_BATCH is 4KB. So
     * nothing is dropped, where acking first meant a burst of fifteen
     * lines lost its tail.
     *
     * A child that sends larger messages than that can still overrun
     * it, which is what out_dropped counts and reports. It is a
     * deliberate ceiling rather than an assumption: the alternative,
     * buffering without limit, turns a misbehaving child into an
     * out-of-memory failure in the shell.
     */
    if (c->is_sink) {

        px_conn_t *dest = (px_conn_t *)c->owner;

        if (!dest)
            printf("posix: %lu bytes from a sink with no owner, dropped\n",
                   (unsigned long)len);
        else if (!dest->port.connected)
            printf("posix: %lu bytes for a session that has gone, dropped\n",
                   (unsigned long)len);

        if (data && len && dest && dest->port.connected)
            conn_out(dest, (const char *)data, (int)len);

        if (dest) out_flush(dest);

        /* Acked even when the bytes had to be dropped. Withholding
         * here would make the child wait forever on a connection that
         * is never going to drain -- turning a truncated line of
         * output into a hung compiler, which is the worse failure. */
        z_port_send_ack(msg);
        return;
    }

    /* The ack goes out FIRST for a terminal session. z_port_send() on
     * the other side is refusing to send more until this arrives, so
     * acking after a long command means the terminal cannot type
     * during it -- and a command that never returns would wedge the
     * connection rather than merely being slow. */
    z_port_send_ack(msg);

    if (!data) return;

    /* Its command is running or waiting its turn: Ctrl+C, or
     * typeahead. */
    if (busy(c)) { busy_input(c, data, len); return; }

    drain_ahead(c);
    feed_bytes(c, data, len);
    out_flush(c);
}

static px_conn_t *tab_conn;
static void tab_put(const char *s, uint32_t n) { conn_out(tab_conn, s, (int)n); }

/* Typed bytes into the line editor, running each line completed. */
static void feed_bytes(px_conn_t *c, const uint8_t *data, uint32_t len) {

    /* Input arriving while a child is running is DROPPED, not queued.
     *
     * Queuing it would mean typing ahead into a shell that is about to
     * print a compiler's output over the top of what was typed, and
     * executing it afterwards without the user having seen the prompt
     * it belongs to. A real terminal would give this to the child;
     * this one cannot, because the child's input is not routed here.
     * Dropping is the honest version of that until 5.2 hands the
     * terminal over properly (docs/posix.md). */
    if (c->waiting) return;

    for (uint32_t i = 0; i < len; i++) {

        /* z_line_feed() owns the editing AND the echo: it hands back
         * the bytes to send so that backspace, history recall and
         * mid-line edits all look right on the far end. Sending them
         * through conn_out() means they are batched with everything
         * else, which is what stops a paste losing its tail -- see
         * out_flush()'s comment. */
        char echo[Z_LINE_ECHO_MAX];
        uint32_t echo_len = 0;

        int r = z_line_feed(&c->line, data[i], echo, &echo_len, sizeof(echo));

        if (echo_len) conn_out(c, echo, (int)echo_len);

        /* Only as the last byte of what arrived: a Tab in the middle is
         * part of something pasted, where completing would put words
         * into the text. */
        if (data[i] == '\t' && i == len - 1) {
            tab_conn = c;
            px_tab(&c->line, PROMPT, tab_put);
        }

        if (r > 0) {
            /* The completed line lives in the line buffer, and
             * z_line_reset() must happen before the next byte -- but
             * px_exec_line() rewrites its argument in place while
             * splitting, so it gets a copy rather than the buffer
             * itself. */
            char linebuf[PX_LINE_MAX];
            int n = 0;
            while (c->line.buf[n] && n < PX_LINE_MAX - 1) {
                linebuf[n] = c->line.buf[n];
                n++;
            }
            linebuf[n] = 0;

            z_line_reset(&c->line);
            run_line(c, linebuf);

            /* The command now runs or waits its turn: what follows it
             * in this burst of typing is typeahead, or its Ctrl+C. */
            busy_input(c, data + i + 1, len - i - 1);
            return;
        }
    }
}

/* Any child that has finished since the last pass.
 *
 * Polled rather than pushed: the kernel has no "process exited"
 * message, and adding one is a bigger change than this needed
 * (docs/kernel.md). At Z_TICK_HZ/10 the cost is one syscall per waiting
 * connection per 100ms, and the latency between a compile finishing and
 * the prompt returning is the same 100ms -- which is below what anyone
 * notices and well above what it costs. */
static void watch_children(void) {

    for (int i = 0; i < PX_MAX_CONNS; i++) {

        px_conn_t *c = &conns[i];
        uint32_t state = 0;
        int32_t status = 0;

        /* NOT `!c->port.connected`: a session whose terminal is away
         * has no port, and it is precisely the one that needs watching
         * -- the child holding its terminal is the child it is waiting
         * for. */
        if (!c->waiting) continue;
        if (!c->port.connected && !c->tty_away) continue;

        z_proc_status(c->sh.child_pid, &state, &status);
        if (state == Z_PROC_STATE_RUNNING) continue;

        /* UNKNOWN as well as EXITED: a child that finished long enough
         * ago to have fallen out of the kernel's exit ring is still
         * finished, and leaving the terminal without a prompt forever
         * would be the worse failure. Its status is 0, which is the
         * same thing this shell assumed about every child before there
         * was a status at all. */
        c->waiting = false;

        /* The child had the terminal. Ask for it back and stop here:
         * term has to actually arrive, as a fresh CONNECT, before
         * anything can be printed. The status waits with the slot and
         * handle_connect() resumes the line. */
        if (c->tty_away) {
            printf("posix: child %lu gone (state %lu); asking term %lu "
                   "to come back to '%s'\n",
                   (unsigned long)c->sh.child_pid, (unsigned long)state,
                   (unsigned long)c->tty_term_pid, instance_name);
            c->resume_pending = true;
            c->resume_status = (int)status;
            px_tty_return(c);
            continue;
        }

        /* The rest of the line, if any, as a command of its own. */
        submit(c, NULL, (int)status);
    }
}

static void serve_init(void *job_mem, size_t job_bytes) {

    if (z_pid_register("posix", instance_name, sizeof(instance_name)))
        printf("posix: starting as pid %ld, registered as '%s'.\n",
               (long)z_getpid(), instance_name);
    else
        printf("posix: starting as pid %ld (name registration failed -- "
               "term will not be able to find this instance by name).\n",
               (long)z_getpid());

    px_fd_init();

    for (int i = 0; i < PX_MAX_CONNS; i++)
        conns[i].port.connected = false;

    /* About 10 ms a slice: a key waits at most that, plus whatever the
     * builtin does between two px_intr() calls (one entry, one line,
     * one chunk). */
    px_job_init(job_mem, job_bytes, Z_TICK_HZ / 100);
}

/*
 * One pass of the main loop (docs/responsive.md, "The shape of a main
 * loop"): every message waiting, then the sessions' own business, then
 * a slice of the command if there is one -- and only if there is none,
 * a sleep.
 */
static void serve_pass(void) {

    z_msg_t msg;
    while (z_msg_read(&msg) == Z_OK) {
        if (msg.subject == Z_PORT_CONNECT) {
            handle_connect(&msg);
        } else if (msg.subject == Z_PORT_DATA) {
            handle_data(&msg);
        } else if (msg.subject == Z_PORT_DATA_ACK) {
            px_conn_t *c = find_conn(&msg);
            if (c) z_port_handle_ack(&c->port, &msg);
        } else if (msg.subject == Z_PORT_CLOSE) {
            handle_close(&msg);
        }
    }

    for (int i = 0; i < PX_MAX_CONNS; i++) drain_ahead(&conns[i]);

    /* Anything that could not be delivered last time. Retried here,
     * where the acks have just been read, never by reading the mailbox
     * from inside the send path. */
    flush_all();

    if (out_dropped) {
        printf("posix: dropped %lu bytes of output (far end not "
               "reading)\n", (unsigned long)out_dropped);
        out_dropped = 0;
    }

    watch_children();
    check_peers();

    if (px_job_pending()) {
        px_shell_t *ended;
        int r = px_job_step(&ended);
        if (ended) job_ended((px_conn_t *)ended->ctx, r);
        flush_all();
        /* Waiting for a terminal's acks: sleep until a message comes
         * (an ack wakes it) rather than spin. Otherwise straight back
         * for the next slice -- no waiting while busy. */
        if (r == PX_STEP_BLOCKED) z_proc_wait(Z_TICK_HZ / 50);
        return;
    }

    /* Blocks rather than spins. docs/app_runtime.md records what the
     * difference is worth on this machine: a `view` JPEG decode went
     * from 7.7s to 3.1s once the other processes stopped busy-waiting.
     * A shell is idle almost all the time, so this is the single most
     * important line in the loop. */
    z_proc_wait(Z_TICK_HZ / 10);
}

#ifndef PX_HOST_MAIN
int main(void) {

    /*
     * The command's stack and the slack below it (job.c): on the
     * process's own stack, in main()'s frame, which lasts as long as
     * the process -- part of APP_STACK, not .bss or the heap.
     *
     * Not the heap, because of malloc(). _sbrk() (zeitlos.c) refuses to
     * grow the heap past the stack pointer of whoever asks; asked from
     * a coroutine whose stack was malloc()ed -- below the heap's end --
     * it refused everything, and diff, cp -r and the port's own send
     * buffers inside a command could not get memory at all (the
     * simulator showed it: tests/stack_sim). Up here the coroutine's
     * stack is above the heap like any other stack, and _sbrk() means
     * what it says.
     */
    uint8_t job_mem[PX_JOB_STACK + PX_JOB_SLACK] __attribute__((aligned(16)));

    /* The stages of a streaming pipe, for the same reason: each but the
     * last runs on a stack of its own, and they call malloc() too
     * (sh.c, "streaming pipes"). About 140 KB of the 4 MB stack. */
    uint8_t pipes_mem[PX_PIPES_MEM] __attribute__((aligned(16)));
    px_pipes_init(pipes_mem, sizeof(pipes_mem));

    serve_init(job_mem, sizeof(job_mem));
    for (;;) serve_pass();
    return 0;
}
#endif
