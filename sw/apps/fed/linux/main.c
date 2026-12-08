/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * fed on Linux: a zfed node as a daemon. docs/fed.md.
 *
 *   fed --dir DIR [--bind ADDR]     run: DIR/fed.cfg, DIR/node.key, DIR/store,
 *                                   and the local interface at DIR/fed.sock
 *
 * and its commands (core/fadmin.c, docs/fed.md "Commands"):
 *
 *   sudo fed key | nodes | add NAME KEY-LINE [sysop=S] [addr=H:P] | set NAME ... | remove NAME
 *            | publisher keygen | trust NETWORK KEY | list save|publish NETWORK FILE | list load FILE
 *
 * --dir defaults to /var/lib/fed when it exists; run as root, fed becomes
 * the owner of that directory before touching anything in it.
 *
 * One poll() loop: the TCP listener, the local socket, the sessions (one
 * outbound at a time, two inbound), and the local clients.
 */
#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
#include <stdio.h>
#include "../../../ext/monocypher/monocypher.h"
#include "../core/fadmin.h"
#include <grp.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include "../core/fnode.h"
#include "../core/fobj.h"
#include "../core/fnet.h"
#include "../../../common/zjson.h"
#include "../../../common/zplat.h"
#include "../core/fkeys.h"

static volatile sig_atomic_t g_stop;
static void on_signal(int s) { (void)s; g_stop = 1; }

static uint32_t now_ms(void) {
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC, &t);
	return (uint32_t)((uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000);
}

static void nonblock(int fd) { fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK); }

// For the address check: a host's IPv4 address, as text.
static bool resolve4(const char *host, char *ip, int cap) {
	struct addrinfo hints, *ai = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_STREAM;
	if (getaddrinfo(host, NULL, &hints, &ai) || !ai) return false;
	bool ok = inet_ntop(AF_INET, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, ip, (socklen_t)cap) != NULL;
	freeaddrinfo(ai);
	return ok;
}

// -- `fed key`, `fed nodes`, `fed add`...: fadmin.c, over the socket --

static const char *g_dir;

static int lx_request(const char *req, const uint8_t *payload, int plen, char *line, int lcap, uint8_t *data, int dcap, void *ctx) {
	(void)ctx;
	struct sockaddr_un ua;
	memset(&ua, 0, sizeof(ua));
	ua.sun_family = AF_UNIX;
	snprintf(ua.sun_path, sizeof(ua.sun_path), "%s/fed.sock", g_dir);
	int fd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (fd < 0 || connect(fd, (struct sockaddr *)&ua, sizeof(ua))) { if (fd >= 0) close(fd); return -1; }
	if (write(fd, req, strlen(req)) < 0 || (plen && write(fd, payload, (size_t)plen) != plen)) { close(fd); return -1; }
	int ll = 0;
	char ch;
	while (ll < lcap - 1 && read(fd, &ch, 1) == 1 && ch != '\n') line[ll++] = ch;
	line[ll] = 0;
	int n = 0;
	if (data && !strncmp(line, "OK ", 3)) {
		int want = atoi(line + 3);
		if (want > dcap) want = dcap;
		while (n < want) { ssize_t r = read(fd, data + n, (size_t)(want - n)); if (r <= 0) break; n += (int)r; }
	}
	close(fd);
	return n;
}

static bool node_seed(const char *dir, uint8_t seed[32]);

// The seed -- the node's key made first if there is none yet, so that
// `sudo fed key` is the first command of a new node.
static bool lx_seed(uint8_t seed[32], void *ctx) { (void)ctx; return node_seed(g_dir, seed); }

static bool lx_write_cfg(const char *text, void *ctx) {
	(void)ctx;
	char p[300], q[310];
	snprintf(p, sizeof(p), "%s/fed.cfg", g_dir);
	snprintf(q, sizeof(q), "%s.new", p);
	FILE *f = fopen(q, "w");
	if (!f) return false;
	bool ok = fputs(text, f) >= 0 && fflush(f) == 0 && fsync(fileno(f)) == 0;
	fclose(f);
	return ok && rename(q, p) == 0;
}

static bool lx_write_secret(const char *name, const char *text, void *ctx) {
	(void)ctx;
	char p[300];
	snprintf(p, sizeof(p), "%s/%s", g_dir, name);
	int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return false;
	size_t n = strlen(text);
	bool ok = write(fd, text, n) == (ssize_t)n && write(fd, "\n", 1) == 1 && fsync(fd) == 0;
	close(fd);
	return ok;
}

static int lx_read_file(const char *path, uint8_t *buf, int cap, void *ctx) {
	(void)ctx;
	FILE *f = fopen(path, "rb");
	if (!f) return -1;
	int n = (int)fread(buf, 1, (size_t)cap, f);
	fclose(f);
	return n;
}

static bool lx_write_file(const char *path, const uint8_t *buf, int n, void *ctx) {
	(void)ctx;
	FILE *f = fopen(path, "wb");
	if (!f) return false;
	bool ok = fwrite(buf, 1, (size_t)n, f) == (size_t)n;
	return fclose(f) == 0 && ok;
}

static bool lx_read_cfg(char *text, int cap, void *ctx) {
	(void)ctx;
	char p[300];
	snprintf(p, sizeof(p), "%s/fed.cfg", g_dir);
	FILE *f = fopen(p, "r");
	if (!f) return false;
	size_t n = fread(text, 1, (size_t)cap - 1, f);
	fclose(f);
	text[n] = 0;
	return true;
}

static void lx_out(const char *line, void *ctx) { (void)ctx; puts(line); }

// Run as root: become the data directory's owner first (bbs, on a
// server), so that nothing in it is ever made or owned by root.
static bool drop_to_owner(const char *dir) {
	struct stat st;
	if (geteuid() != 0 || stat(dir, &st) || st.st_uid == 0) return true;
	if (setgroups(0, NULL) || setgid(st.st_gid) || setuid(st.st_uid)) {
		fprintf(stderr, "fed: cannot become the owner of %s\n", dir);
		return false;
	}
	return true;
}

// The node key: DIR/node.key, 32 random bytes, 0600 -- made if missing.
static bool node_seed(const char *dir, uint8_t seed[32]) {
	char p[300];
	snprintf(p, sizeof(p), "%s/node.key", dir);
	FILE *f = fopen(p, "rb");
	if (f) { bool ok = fread(seed, 1, 32, f) == 32; fclose(f); return ok; }
	plat_random(seed, 32);
	int fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0600);
	if (fd < 0) return false;
	bool ok = write(fd, seed, 32) == 32 && fsync(fd) == 0;
	close(fd);
	return ok;
}

typedef struct { int fd; fsess_t *s; bool connecting; } conn_t;
static conn_t g_conn[FNODE_SESSIONS];
static int g_cfd[FNODE_CLIENTS];

static void conn_end(conn_t *c) {
	if (c->fd >= 0) close(c->fd);
	fnode_session_end(c->s, now_ms());
	c->fd = -1;
	c->s = NULL;
}

// Starts connecting to peer i: non-blocking; finished in the loop.
static void dial(int i) {
	const fcfg_t *cfg = fnode_cfg();
	const fpeer_t *p = &cfg->peers[i];
	conn_t *c = NULL;
	for (int k = 0; k < FNODE_SESSIONS; k++) if (!g_conn[k].s) { c = &g_conn[k]; break; }
	if (!c) return;
	fsess_t *s = fnode_session(true, i, p->host, now_ms());
	if (!s) return;
	c->s = s;
	c->fd = -1;
	char port[8];
	snprintf(port, sizeof(port), "%u", p->port);
	struct addrinfo hints, *ai = NULL;
	memset(&hints, 0, sizeof(hints));
	hints.ai_family = AF_UNSPEC;
	hints.ai_socktype = SOCK_STREAM;
	char why[64];
	if (getaddrinfo(p->host, port, &hints, &ai) || !ai) {
		snprintf(why, sizeof(why), "cannot resolve %s", p->host);
		fsess_abort(s, why);
		conn_end(c);
		return;
	}
	c->fd = socket(ai->ai_family, SOCK_STREAM, 0);
	if (c->fd < 0) { freeaddrinfo(ai); fsess_abort(s, "no socket"); conn_end(c); return; }
	nonblock(c->fd);
	int r = connect(c->fd, ai->ai_addr, ai->ai_addrlen);
	freeaddrinfo(ai);
	if (r < 0 && errno != EINPROGRESS) {
		snprintf(why, sizeof(why), "cannot connect: %s", strerror(errno));
		fsess_abort(s, why);
		conn_end(c);
		return;
	}
	c->connecting = true;
}

int main(int argc, char **argv) {
	const char *dir = NULL, *bind_addr = "0.0.0.0", *network = NULL;
	int cmd_at = 0;
	for (int i = 1; i < argc; i++) {
		if (fadmin_is_command(argv[i])) { cmd_at = i; break; }
		if (!strcmp(argv[i], "--dir") && i + 1 < argc) dir = argv[++i];
		else if (!strcmp(argv[i], "--network") && i + 1 < argc) network = argv[++i];
		else if (!strcmp(argv[i], "--bind") && i + 1 < argc) bind_addr = argv[++i];
		else { fprintf(stderr, "usage: fed [--dir DIR] [--bind ADDR]                 run the node\n"
			"       fed [--dir DIR] key | nodes                     this node's key line; the network's list\n"
			"       fed [--dir DIR] add NAME KEY-LINE [sysop=S] [addr=HOST:PORT]\n"
			"       fed [--dir DIR] set NAME [sysop=S] [addr=HOST:PORT] [name=N] [key=KEY-LINE] | remove NAME\n"
			"       fed [--dir DIR] publisher keygen | trust NETWORK KEY | list save|publish NETWORK FILE | list load FILE\n"
			"  (--dir: /var/lib/fed when it exists; --network NAME where fed.cfg names several)\n"); return 2; }
	}
	if (!dir) {
		struct stat st;
		if (!stat("/var/lib/fed", &st) && S_ISDIR(st.st_mode)) dir = "/var/lib/fed";
		else { fprintf(stderr, "fed: no /var/lib/fed -- say where: --dir DIR\n"); return 2; }
	}
	if (!drop_to_owner(dir)) return 1;
	if (cmd_at) {
		static char where[320];
		fadmin_io_t io;
		memset(&io, 0, sizeof(io));
		io.request = lx_request;
		io.seed = lx_seed;
		io.slh = true;
		io.read_cfg = lx_read_cfg;
		io.write_cfg = lx_write_cfg;
		io.write_secret = lx_write_secret;
		io.read_file = lx_read_file;
		io.write_file = lx_write_file;
		io.out = lx_out;
		snprintf(where, sizeof(where), "%s/node.key", dir);
		io.private_key_where = where;
		io.how_to_start = "sudo systemctl start fed";
		io.how_to_restart = "sudo systemctl restart fed";
		g_dir = dir;
		return fadmin(&io, network, argc - cmd_at, argv + cmd_at);
	}
	mkdir(dir, 0700);
	uint8_t seed[32];
	if (!node_seed(dir, seed)) { fprintf(stderr, "fed: cannot read or make %s/node.key\n", dir); return 1; }
	char err[160];
	fnode_set_resolver(resolve4);
	if (fnode_start(dir, seed, FNODE_SLH | FNODE_FAST, err, sizeof(err))) { fprintf(stderr, "fed: %s\n", err); return 1; }
	memset(seed, 0, sizeof(seed));
	const fcfg_t *cfg = fnode_cfg();
	signal(SIGINT, on_signal);
	signal(SIGTERM, on_signal);
	signal(SIGPIPE, SIG_IGN);

	int lfd = -1;
	if (cfg->listen) {
		struct sockaddr_in a;
		memset(&a, 0, sizeof(a));
		a.sin_family = AF_INET;
		a.sin_port = htons(cfg->listen);
		if (inet_pton(AF_INET, bind_addr, &a.sin_addr) != 1) { fprintf(stderr, "fed: bad --bind\n"); return 1; }
		lfd = socket(AF_INET, SOCK_STREAM, 0);
		int one = 1;
		setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
		if (bind(lfd, (struct sockaddr *)&a, sizeof(a)) || listen(lfd, 4)) { perror("fed: listen"); return 1; }
		nonblock(lfd);
	}
	struct sockaddr_un ua;
	memset(&ua, 0, sizeof(ua));
	ua.sun_family = AF_UNIX;
	snprintf(ua.sun_path, sizeof(ua.sun_path), "%s/fed.sock", dir);
	unlink(ua.sun_path);
	int ufd = socket(AF_UNIX, SOCK_STREAM, 0);
	if (bind(ufd, (struct sockaddr *)&ua, sizeof(ua)) || listen(ufd, 4)) { perror("fed: local socket"); return 1; }
	chmod(ua.sun_path, 0600);
	nonblock(ufd);
	{
		char h[FKEYS_LINE + 1], line[300];
		fkeys_line(h);
		snprintf(line, sizeof(line), "fed: %s up, key line %s, %s", cfg->name[0] ? cfg->name : "node", h,
			cfg->listen ? "listening" : "outbound only");
		plat_log(line);
	}
	for (int i = 0; i < FNODE_SESSIONS; i++) { g_conn[i].fd = -1; g_conn[i].s = NULL; }
	for (int i = 0; i < FNODE_CLIENTS; i++) g_cfd[i] = -1;

	while (!g_stop) {
		uint32_t t = now_ms();
		int due = fnode_due(t);
		if (due >= 0) dial(due);

		struct pollfd pf[2 + FNODE_SESSIONS + FNODE_CLIENTS];
		int np = 0, li = -1, ui, si[FNODE_SESSIONS], ci[FNODE_CLIENTS];
		if (lfd >= 0) { li = np; pf[np++] = (struct pollfd){ lfd, POLLIN, 0 }; }
		ui = np; pf[np++] = (struct pollfd){ ufd, POLLIN, 0 };
		for (int i = 0; i < FNODE_SESSIONS; i++) {
			si[i] = -1;
			conn_t *c = &g_conn[i];
			if (!c->s || c->fd < 0) continue;
			const uint8_t *p;
			short ev = POLLIN;
			if (c->connecting || fsess_output(c->s, &p)) ev |= POLLOUT;
			si[i] = np; pf[np++] = (struct pollfd){ c->fd, ev, 0 };
		}
		for (int i = 0; i < FNODE_CLIENTS; i++) {
			ci[i] = -1;
			if (g_cfd[i] < 0) continue;
			const uint8_t *p;
			short ev = POLLIN;
			if (fnode_client_output(i, &p)) ev |= POLLOUT;
			ci[i] = np; pf[np++] = (struct pollfd){ g_cfd[i], ev, 0 };
		}
		poll(pf, (nfds_t)np, 200);
		t = now_ms();

		if (li >= 0 && (pf[li].revents & POLLIN)) {
			struct sockaddr_storage sa;
			socklen_t sl = sizeof(sa);
			int fd = accept(lfd, (struct sockaddr *)&sa, &sl);
			if (fd >= 0) {
				char addr[64] = "?";
				if (sa.ss_family == AF_INET) inet_ntop(AF_INET, &((struct sockaddr_in *)&sa)->sin_addr, addr, sizeof(addr));
				else if (sa.ss_family == AF_INET6) inet_ntop(AF_INET6, &((struct sockaddr_in6 *)&sa)->sin6_addr, addr, sizeof(addr));
				conn_t *c = NULL;
				for (int k = 0; k < FNODE_SESSIONS; k++) if (!g_conn[k].s) { c = &g_conn[k]; break; }
				fsess_t *s = (c && fnode_admit(addr, t)) ? fnode_session(false, -1, addr, t) : NULL;
				if (!s) close(fd);				// busy, or waiting out a limit: nothing read, nothing said
				else { nonblock(fd); c->fd = fd; c->s = s; c->connecting = false; }
			}
		}
		if (pf[ui].revents & POLLIN) {
			int fd = accept(ufd, NULL, NULL);
			if (fd >= 0) {
				int id = fnode_client_open();
				if (id < 0) close(fd);
				else { nonblock(fd); g_cfd[id] = fd; }
			}
		}
		for (int i = 0; i < FNODE_SESSIONS; i++) {
			conn_t *c = &g_conn[i];
			if (!c->s) continue;
			if (c->fd < 0) { conn_end(c); continue; }
			short re = si[i] >= 0 ? pf[si[i]].revents : 0;
			if (c->connecting) {
				if (!(re & (POLLOUT | POLLERR | POLLHUP))) { fsess_poll(c->s, t); if (c->s->state != FS_RUNNING) conn_end(c); continue; }
				int e = 0; socklen_t el = sizeof(e);
				getsockopt(c->fd, SOL_SOCKET, SO_ERROR, &e, &el);
				if (e) {
					char why[64];
					snprintf(why, sizeof(why), "cannot connect: %s", strerror(e));
					fsess_abort(c->s, why);
					conn_end(c);
					continue;
				}
				c->connecting = false;
			}
			if (re & POLLIN) {
				uint8_t b[4096];
				ssize_t r = read(c->fd, b, sizeof(b));
				if (r > 0) fsess_input(c->s, b, (uint32_t)r);
				else if (r == 0 || (errno != EAGAIN && errno != EINTR)) fsess_closed(c->s);
			}
			const uint8_t *p;
			uint32_t n;
			while (c->s->state != FS_FAILED && (n = fsess_output(c->s, &p)) > 0) {
				ssize_t w = write(c->fd, p, n);
				if (w <= 0) break;
				fsess_consumed(c->s, (uint32_t)w);
			}
			fsess_poll(c->s, t);
			if (c->s->state != FS_RUNNING) conn_end(c);
		}
		for (int i = 0; i < FNODE_CLIENTS; i++) {
			if (g_cfd[i] < 0) continue;
			short re = ci[i] >= 0 ? pf[ci[i]].revents : 0;
			if (re & POLLIN) {
				uint8_t b[4096];
				ssize_t r = read(g_cfd[i], b, sizeof(b));
				if (r > 0) fnode_client_input(i, b, (uint32_t)r);
				else if (r == 0 || (errno != EAGAIN && errno != EINTR)) { close(g_cfd[i]); g_cfd[i] = -1; fnode_client_close(i); continue; }
			}
			const uint8_t *p;
			uint32_t n;
			while ((n = fnode_client_output(i, &p)) > 0) {
				ssize_t w = write(g_cfd[i], p, n);
				if (w <= 0) break;
				fnode_client_consumed(i, (uint32_t)w);
			}
		}
		fnode_tick(t);
	}
	// Before stopping: whatever clients have already sent -- an ACK in
	// flight above all. Delivery is at least once (an object counts as
	// delivered when its ACK is processed), so an unread ACK means the
	// object comes again after a restart; a clean stop should not cause
	// that. (A crash still can: consumers ignore repeats by object id.)
	for (int i = 0; i < FNODE_CLIENTS; i++) {
		if (g_cfd[i] < 0) continue;
		uint8_t b[4096];
		ssize_t r;
		while ((r = read(g_cfd[i], b, sizeof(b))) > 0) fnode_client_input(i, b, (uint32_t)r);
		close(g_cfd[i]);
		g_cfd[i] = -1;
		fnode_client_close(i);
	}
	for (int i = 0; i < FNODE_SESSIONS; i++) if (g_conn[i].s) conn_end(&g_conn[i]);
	fnode_stop();
	unlink(ua.sun_path);
	plat_log("fed: stopped");
	return 0;
}
