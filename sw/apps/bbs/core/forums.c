/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * bbs -- the sysop's forum editor, and the network's forums. docs/bbs.md,
 * "Forums" and "The network's forums".
 *
 * Sysop, F: the forums -- add, change, delete, move, put on the network
 * or make local again -- written back to forums.cfg (forums_save(): every
 * other byte of it kept). Nothing is ever lost:
 *
 *   - a forum deleted keeps its messages (msgs/<tag>.*); its line goes to
 *     <datadir>/forums-removed, and R brings it back as it was. Messages
 *     on disk that no forum has (a forums.cfg changed by hand) are offered
 *     back too;
 *   - a forum made local keeps its messages; only its topic goes.
 *
 * While the BBS runs, a deleted forum keeps its slot (bbs_area[].gone):
 * no forum ever changes its number under a caller reading one.
 *
 * The network's forums: the BBS that holds the network's publisher key
 * publishes its federated forums on <network>/forums (bbs.forums, a state
 * object under the publisher key, which fed checks):
 *
 *   {"network": "t", "forums": [{"topic": "t/forum/general", "name": "General", "desc": "..."}]}
 *
 * Every other BBS in the network carries them all as they arrive -- under
 * a tag of its own, a free one if the topic's last part is taken here:
 * nothing of the BBS's own is renamed or merged -- except those its sysop
 * dropped (<datadir>/forums-dropped). Sysop, F, N shows them: carry,
 * drop, or attach one to a local forum.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bbs_int.h"
#include "../../../common/zjson.h"

#define REMOVED_KEEP 64
#define DROPPED_KEEP 64
#define NETF_KEEP    48                // the networks' forums, all of them

static int nidx(node_t *n) { return node_index(n); }
// Does this BBS publish the network a topic (or a network name) is in?
static void net_of(const char *topic, char net[33]) { snprintf(net, 33, "%.*s", (int)strcspn(topic, "/"), topic); }
static bool publisher(const char *topic_or_net) {
	char net[33];
	net_of(topic_or_net, net);
	return fed_publisher_of(net) != NULL;
}

// Text from a caller or the network, for forums.cfg: no controls, no ';'
// (its separator), no tab (the small files' one); UTF-8 kept.
static void cfg_text(char *dst, size_t cap, const char *src) {
	char t[200];
	size_t o = 0;
	for (const unsigned char *s = (const unsigned char *)src; *s && o + 1 < sizeof(t); s++) {
		unsigned char c = *s;
		if (c == 0xC2 && s[1] >= 0x80 && s[1] <= 0x9F) { s++; continue; }	// a C1 control
		if (c < 0x20 || c == 0x7F) c = ' ';
		if (c == ';') c = ',';
		t[o++] = (char)c;
	}
	t[o] = 0;
	char *a = t;
	while (*a == ' ') a++;
	for (size_t l = strlen(a); l && a[l - 1] == ' '; ) a[--l] = 0;
	utf8_copy(dst, cap, a);
}

// -- the small files --

// A tab file's line with `val` in field f: its number, or -1.
static int tab_find(const char *rel, int keep, int f, const char *val) {
	char *lines[REMOVED_KEEP], v[120];
	int k = tab_load(rel, lines, keep < REMOVED_KEEP ? keep : REMOVED_KEEP);
	for (int i = 0; i < k; i++) { tab_field(lines[i], f, v, sizeof(v)); if (!strcmp(v, val)) return i; }
	return -1;
}

static void tab_drop(const char *rel, int keep, int i) {
	char *lines[REMOVED_KEEP];
	int k = tab_load(rel, lines, keep < REMOVED_KEEP ? keep : REMOVED_KEEP);
	if (i < 0 || i >= k) return;
	memmove(lines + i, lines + i + 1, sizeof(char *) * (size_t)(k - i - 1));
	tab_store(rel, lines, k - 1, NULL, keep);
}

static void tab_add(const char *rel, int keep, const char *line) {
	char *lines[REMOVED_KEEP];
	int k = tab_load(rel, lines, keep < REMOVED_KEEP ? keep : REMOVED_KEEP);
	tab_store(rel, lines, k, line, keep);
}

static bool dropped(const char *topic) { return tab_find("forums-dropped", DROPPED_KEEP, 1, topic) >= 0; }
static void drop_add(const char *topic) {
	char l[140];
	if (dropped(topic)) return;
	snprintf(l, sizeof(l), "%u\t%s", (unsigned)plat_now(), topic);
	tab_add("forums-dropped", DROPPED_KEEP, l);
}
static void drop_del(const char *topic) {
	int i = tab_find("forums-dropped", DROPPED_KEEP, 1, topic);
	if (i >= 0) tab_drop("forums-dropped", DROPPED_KEEP, i);
}

// forums-removed: "time<TAB>the forum's forums.cfg line"
static void removed_line_tag(const char *line, char *tag, size_t cap) {
	char l[300];
	tab_field(line, 1, l, sizeof(l));
	size_t t = strcspn(l, ";");
	while (t && l[t - 1] == ' ') t--;
	snprintf(tag, cap, "%.*s", (int)(t < cap ? t : cap - 1), l);
}

static int removed_find(const char *tag) {
	char *lines[REMOVED_KEEP], t[AREA_TAG_MAX + 2];
	int k = tab_load("forums-removed", lines, REMOVED_KEEP);
	for (int i = 0; i < k; i++) { removed_line_tag(lines[i], t, sizeof(t)); if (!strcmp(t, tag)) return i; }
	return -1;
}

// Is this tag free for a new forum: no forum has it, and no removed one
// (whose messages would become the new forum's)?
static bool tag_free(const char *tag) {
	return forum_tag_ok(tag) && strcmp(tag, "mail") && area_find(tag) < 0 && removed_find(tag) < 0 && !area_files(tag);
}

static int area_of_topic(const char *topic, bool with_gone) {
	for (int a = 1; a < bbs_nareas; a++)
		if (bbs_area[a].topic[0] && !strcmp(bbs_area[a].topic, topic) && (with_gone || !bbs_area[a].gone)) return a;
	return -1;
}

// -- the network's forums --

// The forums this BBS puts on a network, as JSON; its length.
static int forums_json(const char *net, char *out, int cap) {
	char pre[40], s[200];
	int o = snprintf(out, (size_t)cap, "{\"network\": \"%s\", \"forums\": [", net), k = 0;
	snprintf(pre, sizeof(pre), "%s/", net);
	for (int a = 1; a < bbs_nareas && o < cap; a++) {
		area_t *ar = &bbs_area[a];
		if (ar->gone || strncmp(ar->topic, pre, strlen(pre))) continue;
		o += snprintf(out + o, (size_t)(cap - o), "%s\n {\"topic\": \"%s\", \"name\": \"", k++ ? "," : "", ar->topic);
		// names and descriptions: no quotes or backslashes in them, as JSON
		utf8_copy(s, sizeof(s), ar->name);
		for (char *c = s; *c; c++) if (*c == '"' || *c == '\\') *c = '\'';
		o += snprintf(out + o, (size_t)(cap - o), "%s\", \"desc\": \"", s);
		utf8_copy(s, sizeof(s), ar->desc);
		for (char *c = s; *c; c++) if (*c == '"' || *c == '\\') *c = '\'';
		o += snprintf(out + o, (size_t)(cap - o), "%s\"}", s);
	}
	if (o < cap) o += snprintf(out + o, (size_t)(cap - o), "]}\n");
	return o < cap ? o : -1;
}

// The publisher's BBS: each network's forums published, if they changed
// since the last time (<datadir>/net-forums-<network>.json).
static void publish_one(const char *net) {
	static char js[4096];
	char p[BBS_PATH_MAX], was[256], rel[60];
	int n = forums_json(net, js, sizeof(js));
	snprintf(rel, sizeof(rel), "net-forums-%s.json", net);
	if (n < 0 || !bbs_path(p, rel)) return;
	// the same as last time: nothing to do
	bool same = plat_size(p) == n;
	int h = same ? plat_open(p, PLAT_READ) : -1;
	for (int o = 0; h >= 0 && same && o < n; ) {
		int r = plat_read(h, was, (int)sizeof(was));
		if (r <= 0 || memcmp(was, js + o, (size_t)r)) same = false;
		o += r > 0 ? r : 0;
	}
	if (h >= 0) plat_close(h);
	if (same) return;
	if (!fed_publish_forums(net, js, (uint32_t)n)) return;
	h = plat_open(p, PLAT_CREATE);
	if (h >= 0) { plat_write(h, js, n); plat_close(h); }
}

void forums_publish(void) {
	for (int i = 0; i < fed_published(); i++) publish_one(fed_published_net(i));
}

// A free tag for a network forum: its topic's last part, else that and
// the network's name, else numbered.
static void free_tag(const char *topic, char *tag) {
	const char *last = strrchr(topic, '/');
	char base[AREA_TAG_MAX + 1];
	int o = 0;
	for (const char *s = last ? last + 1 : topic; *s && o < AREA_TAG_MAX; s++)
		if ((*s >= 'a' && *s <= 'z') || (*s >= '0' && *s <= '9') || *s == '-' || *s == '_') base[o++] = *s;
	base[o] = 0;
	if (!o) snprintf(base, sizeof(base), "forum");
	if (tag_free(base)) { snprintf(tag, AREA_TAG_MAX + 1, "%s", base); return; }
	char net[33];
	net_of(topic, net);
	int nl = (int)strlen(net);
	int keep = AREA_TAG_MAX - 1 - (nl < 8 ? nl : 8);
	snprintf(tag, AREA_TAG_MAX + 1, "%.*s-%.*s", keep, base, 8, net);
	if (tag_free(tag)) return;
	for (int i = 2; i < 100; i++) {
		snprintf(tag, AREA_TAG_MAX + 1, "%.*s%d", AREA_TAG_MAX - 2, base, i);
		if (tag_free(tag)) return;
	}
	tag[0] = 0;
}

// A network forum carried here: a forum of its own. Its number, or -1.
static int carry(const char *topic, const char *name, const char *desc) {
	char tag[AREA_TAG_MAX + 1];
	int a = area_of_topic(topic, true);
	if (a > 0 && bbs_area[a].gone) {
		// deleted while running, then wanted again: as it was
		bbs_area[a].gone = false;
		bbs_area[a].dirty = true;
		return a;
	}
	if (a > 0) return a;
	free_tag(topic, tag);
	if (!tag[0] || (a = area_append(tag)) < 0) return -1;
	area_t *ar = &bbs_area[a];
	cfg_text(ar->name, sizeof(ar->name), name[0] ? name : tag);
	cfg_text(ar->desc, sizeof(ar->desc), desc);
	ar->rlevel = 0;
	ar->wlevel = 10;
	utf8_copy(ar->topic, sizeof(ar->topic), topic);
	return a;
}

// <network>/forums arrived (fed checked the publisher key's signature):
// kept for the N screen (net-forums: every network's, a line each), and
// every forum not here and not dropped carried.
void netforums_arrived(const char *net, const char *js, uint32_t len) {
	int cap, carried = 0;
	zjson_tok_t *t = fed_tokens(&cap);
	char pre[40], line[400], topic[100], name[60], desc[100], nm[48], ds[96];
	static char keep[NETF_KEEP][248];		// topic, name, description: 96 + 47 + 95 and tabs
	int nk = 0, first;
	if (publisher(net)) return;					// its own
	if (zjson_parse(js, len, t, (uint32_t)cap, NULL) < 1 || t[0].type != ZJ_OBJECT) return;
	int arr = zjson_get(js, t, 0, "forums");
	if (arr < 0 || t[arr].type != ZJ_ARRAY) return;
	snprintf(pre, sizeof(pre), "%s/", net);
	// the other networks' lines, as they were
	{
		char *lines[NETF_KEEP];
		int k = tab_load("net-forums", lines, NETF_KEEP);
		for (int i = 0; i < k && nk < NETF_KEEP; i++)
			if (strncmp(lines[i], pre, strlen(pre))) utf8_copy(keep[nk++], sizeof(keep[0]), lines[i]);
	}
	first = nk;
	int e = arr + 1;
	for (uint32_t i = 0; i < t[arr].size && nk < NETF_KEEP; i++, e = zjson_next(t, e)) {
		int kt = zjson_get(js, t, e, "topic"), kn = zjson_get(js, t, e, "name"), kd = zjson_get(js, t, e, "desc");
		if (kt < 0 || !zjson_str(js, &t[kt], topic, sizeof(topic)) || !forum_topic_ok(topic) || strncmp(topic, pre, strlen(pre))) continue;
		name[0] = desc[0] = 0;
		if (kn >= 0) zjson_str(js, &t[kn], name, sizeof(name));
		if (kd >= 0) zjson_str(js, &t[kd], desc, sizeof(desc));
		cfg_text(nm, sizeof(nm), name);
		cfg_text(ds, sizeof(ds), desc);
		snprintf(keep[nk++], sizeof(keep[0]), "%s\t%s\t%s", topic, nm, ds);
	}
	// net-forums: the list as it came, for the N screen
	{
		char p[BBS_PATH_MAX], tmp[BBS_PATH_MAX];
		if (bbs_path(p, "net-forums") && bbs_path(tmp, "net-forums.new")) {
			int h = plat_open(tmp, PLAT_CREATE);
			if (h >= 0) {
				for (int i = 0; i < nk; i++) { plat_write(h, keep[i], (int)strlen(keep[i])); plat_write(h, "\n", 1); }
				plat_close(h);
				plat_rename(tmp, p);
			}
		}
	}
	for (int i = first; i < nk; i++) {
		utf8_copy(line, sizeof(line), keep[i]);
		tab_field(line, 0, topic, sizeof(topic));
		tab_field(line, 1, nm, sizeof(nm));
		tab_field(line, 2, ds, sizeof(ds));
		if (area_of_topic(topic, false) > 0 || dropped(topic)) continue;
		int a = carry(topic, nm, ds);
		if (a < 0) { bbs_logf("fed: %s's forum %s not carried: no room for more forums", net, topic); continue; }
		bbs_logf("fed: %s's forum %s carried, as %s", net, topic, bbs_area[a].tag);
		carried++;
	}
	if (carried) { forums_save(); fed_areas_changed(); }
}

// The BBS left its network: its forums local, their messages kept.
void forums_left(const char *net) {
	char pre[40], p[BBS_PATH_MAX];
	int k = 0;
	snprintf(pre, sizeof(pre), "%s/", net);
	for (int a = 1; a < bbs_nareas; a++)
		if (!strncmp(bbs_area[a].topic, pre, strlen(pre))) { bbs_area[a].topic[0] = 0; bbs_area[a].dirty = true; k++; }
	if (k) forums_save();
	// its lines in net-forums out; what it published here forgotten
	{
		char *lines[NETF_KEEP];
		int n = tab_load("net-forums", lines, NETF_KEEP), m = 0;
		for (int i = 0; i < n; i++) if (strncmp(lines[i], pre, strlen(pre))) lines[m++] = lines[i];
		tab_store("net-forums", lines, m, NULL, NETF_KEEP);
	}
	char rel[60];
	snprintf(rel, sizeof(rel), "net-forums-%s.json", net);
	if (bbs_path(p, rel)) plat_unlink(p);
	bbs_logf("left %s: %d forum%s local now, their messages kept", net, k, k == 1 ? "" : "s");
}

// The BBS started a network: all its local forums put on it.
int forums_share_all(const char *net) {
	int k = 0;
	for (int a = 1; a < bbs_nareas; a++) {
		area_t *ar = &bbs_area[a];
		char topic[100];
		if (ar->gone || ar->topic[0]) continue;
		snprintf(topic, sizeof(topic), "%s/forum/%s", net, ar->tag);
		if (area_of_topic(topic, true) > 0) continue;
		utf8_copy(ar->topic, sizeof(ar->topic), topic);
		ar->dirty = true;
		k++;
	}
	if (k) { forums_save(); fed_areas_changed(); }
	return k;
}

// ------------------------------------------------------------------
// the screens
// ------------------------------------------------------------------

// Rows: the forums (not deleted), in order; N_FORUMS_GONE: removed ones
// then those found on disk; N_NETFORUMS: the network's.
#define GONE_MAX 64
static char g_disk[GONE_MAX][AREA_TAG_MAX + 1];		// msgs on disk, no forum
static int g_ndisk;

static int fe_rows(node_t *n) {
	int k = 0;
	if (n->state == N_FORUMS || n->state == N_FORUM_CONFIRM) {
		for (int a = 1; a < bbs_nareas; a++) if (!bbs_area[a].gone) k++;
		return k;
	}
	char *lines[REMOVED_KEEP];
	if (n->state == N_NETFORUMS || n->state == N_NETF_CONFIRM) return tab_load("net-forums", lines, NETF_KEEP);
	return tab_load("forums-removed", lines, REMOVED_KEEP) + g_ndisk;
}

static int row_area(int i) {
	for (int a = 1; a < bbs_nareas; a++) if (!bbs_area[a].gone && i-- == 0) return a;
	return -1;
}

// What's on disk with no forum and no removed line: offered back too.
static void disk_scan(void) {
	char *names = g_ftext;				// free between forums.cfg's reads
	char p[BBS_PATH_MAX];
	g_ndisk = 0;
	if (!bbs_path(p, "msgs")) return;
	int k = plat_list(p, names, FORUMS_CFG_MAX);
	const char *s = names;
	for (int i = 0; i < k && g_ndisk < GONE_MAX; i++, s += strlen(s) + 1) {
		size_t l = strlen(s);
		if (l < 5 || l - 4 > AREA_TAG_MAX || strcmp(s + l - 4, ".idx")) continue;
		char tag[AREA_TAG_MAX + 1];
		snprintf(tag, sizeof(tag), "%.*s", (int)(l - 4), s);
		if (!forum_tag_ok(tag) || !strcmp(tag, "mail")) continue;
		int a = area_find(tag);
		if ((a > 0 && !bbs_area[a].gone) || removed_find(tag) >= 0) continue;
		if (a > 0 && bbs_area[a].gone) continue;		// in forums-removed already
		utf8_copy(g_disk[g_ndisk++], sizeof(g_disk[0]), tag);
	}
}

static int page(node_t *n) { int p = out_rows(n) - 6; return p < 3 ? 3 : p; }

static void keys(node_t *n, const char *note) {
	char s[220];
	char *lines[REMOVED_KEEP];
	if (note) snprintf(s, sizeof(s), " %s", note);
	else if (n->state == N_FORUMS) {
		int r = tab_load("forums-removed", lines, REMOVED_KEEP);
		snprintf(s, sizeof(s), " |15A|07dd |15E|07dit |15D|07elete |15[ ]|07 move |15T|07 network/local%s%s%s |15Q|07uit",
			r || g_ndisk ? " |15R|07emoved" : "", bbs_nnets > fed_published() ? " |15N|07 networks'" : "", "");
	} else if (n->state == N_FORUMS_GONE) snprintf(s, sizeof(s), " |15Enter|07 bring it back, with its messages   |15Q|07 back");
	else snprintf(s, sizeof(s), " |15C|07arry   |15D|07rop   |15A|07ttach to a forum here   |15Q|07 back");
	out_status(n, s);
	if (n->ansi) out_goto(n, out_rows(n), out_cols(n) - 1);
}

static void draw_row(node_t *n, int i) {
	char line[300], c1[60], c2[80], c3[120];
	bool bar = i == n->ui_bar;
	if (n->state == N_FORUMS || n->state == N_FORUM_CONFIRM) {
		int a = row_area(i);
		if (a < 0) return;
		area_t *ar = &bbs_area[a];
		utf8_pad(c1, sizeof(c1), ar->tag, 12);
		utf8_pad(c2, sizeof(c2), ar->name, 24);
		snprintf(c3, sizeof(c3), "%4u %5u  %s", ar->rlevel, ar->wlevel, ar->topic[0] ? ar->topic : "local");
		snprintf(line, sizeof(line), "%c %s %s %s", !n->ansi && bar ? '>' : ' ', c1, c2, c3);
	} else if (n->state == N_FORUMS_GONE) {
		char *lines[REMOVED_KEEP], l[300], tag[AREA_TAG_MAX + 2], name[60], when[20], t[16];
		int k = tab_load("forums-removed", lines, REMOVED_KEEP);
		if (i < k) {
			int j = k - 1 - i;							// the newest first
			utf8_copy(l, sizeof(l), lines[j]);
			removed_line_tag(l, tag, sizeof(tag));
			tab_field(l, 0, t, sizeof(t));
			fmt_time((uint32_t)strtoul(t, NULL, 10), when);
			char cf[300];
			tab_field(l, 1, cf, sizeof(cf));
			char *s = strchr(cf, ';');
			snprintf(name, sizeof(name), "%.*s", s ? (int)strcspn(s + 1, ";") : 0, s ? s + 1 : "");
			cfg_text(name, sizeof(name), name);
			utf8_pad(c1, sizeof(c1), tag, 12);
			utf8_pad(c2, sizeof(c2), name, 24);
			snprintf(line, sizeof(line), "%c %s %s removed %s", !n->ansi && bar ? '>' : ' ', c1, c2, when);
		} else if (i - k < g_ndisk) {
			utf8_pad(c1, sizeof(c1), g_disk[i - k], 12);
			utf8_pad(c2, sizeof(c2), "", 24);
			snprintf(line, sizeof(line), "%c %s %s messages on disk, no forum", !n->ansi && bar ? '>' : ' ', c1, c2);
		} else return;
	} else {
		char *lines[NETF_KEEP], l[400], topic[100], name[60], here[80];
		int k = tab_load("net-forums", lines, NETF_KEEP);
		if (i >= k) return;
		utf8_copy(l, sizeof(l), lines[i]);
		tab_field(l, 0, topic, sizeof(topic));
		tab_field(l, 1, name, sizeof(name));
		int a = area_of_topic(topic, false);
		if (a > 0) snprintf(here, sizeof(here), "carried, as %s", bbs_area[a].tag);
		else utf8_copy(here, sizeof(here), dropped(topic) ? "dropped" : "not here");
		utf8_pad(c1, sizeof(c1), name[0] ? name : topic, 20);
		utf8_pad(c2, sizeof(c2), topic, 28);
		snprintf(line, sizeof(line), "%c %s %s %s", !n->ansi && bar ? '>' : ' ', c1, c2, here);
	}
	if (n->ansi) { out_goto(n, 4 + i - n->ui_row, 1); out_eol(n); }
	if (bar && n->ansi) out_rev(n, true);
	out_text(n, line);
	if (bar && n->ansi) out_rev(n, false);
	if (!n->ansi) out_nl(n);
}

static void draw(node_t *n) {
	char right[80];
	int rows = fe_rows(n);
	if (n->ui_bar >= rows) n->ui_bar = rows ? rows - 1 : 0;
	int p = page(n);
	if (n->ui_bar < n->ui_row) n->ui_row = n->ui_bar;
	if (n->ui_bar >= n->ui_row + p) n->ui_row = n->ui_bar - p + 1;
	if (n->state == N_FORUMS) {
		int o = snprintf(right, sizeof(right), "%d forum%s", rows, rows == 1 ? "" : "s");
		for (int i = 0; i < bbs_nnets && o < (int)sizeof(right); i++)
			o += snprintf(right + o, sizeof(right) - (size_t)o, "%s%s", i ? ", " : " \xC2\xB7 in ", bbs_nets[i]);
		out_titlebar(n, "Forums", right);
		out_nl(n);
		out_mci(n, "|15  Tag          Name                     Read Write  Network|07");
	} else if (n->state == N_FORUMS_GONE) {
		out_titlebar(n, "Forums removed", "each with its messages");
		out_nl(n);
		out_mci(n, "|15  Tag          Name|07");
	} else {
		out_titlebar(n, "The networks' forums", "from their publishers");
		out_nl(n);
		out_mci(n, "|15  Forum                Topic                        Here|07");
	}
	out_nl(n);
	for (int i = n->ui_row; i < rows && i < n->ui_row + p; i++) draw_row(n, i);
	if (!rows) out_text(n, n->state == N_NETFORUMS ? "  None yet: they come from the network's publisher." : "  None.");
	keys(n, NULL);
}

static void open_list(node_t *n, nstate_t st) {
	if (n->ui_id != UI_FORUMED + (int)st) { n->ui_id = UI_FORUMED + (int)st; n->ui_bar = 0; n->ui_row = 0; }
	n->ui_n = 0;
	set_state(n, st);
	if (st == N_FORUMS_GONE || st == N_FORUMS) disk_scan();
	draw(n);
}

void forums_edit_show(node_t *n) {
	if (!(n->user.flags & USER_F_SYSOP)) return;
	open_list(n, N_FORUMS);
}

static void changed(node_t *n, const char *what) {
	if (!forums_save()) {
		bbs_logf("node %d: %s: forums.cfg could not be written", nidx(n) + 1, n->user.handle);
		keys(n, "|12forums.cfg could not be written|07 -- the change holds until the BBS restarts.");
		fed_areas_changed();
		return;
	}
	bbs_logf("node %d: %s %s", nidx(n) + 1, n->user.handle, what);
	fed_areas_changed();
}

// Is someone writing in forum a (a post would be lost)?
static bool writing_in(node_t *self, int a) {
	for (int i = 0; i < BBS_NODES_MAX; i++) {
		node_t *o = bbs_node[i];
		if (!o || o == self || !o->logged_in || o->area != a) continue;
		switch (o->state) {
		case N_POST_TO: case N_POST_SUBJ: case N_QUOTE_ASK: case N_SEND: case N_EDIT: case N_ZETTA: return true;
		default: break;
		}
	}
	return false;
}

// Callers in a forum just deleted: back to the menu, told.
static void out_of(int a) {
	for (int i = 0; i < BBS_NODES_MAX; i++) {
		node_t *o = bbs_node[i];
		if (!o || !o->logged_in || o->area != a) continue;
		o->area = 0;
		if (o->state == N_READ || o->state == N_AREA_MENU || o->state == N_PAGER) {
			out_mci(o, "\r\n|12The sysop has just removed this forum.|07\r\n");
			anykey(o, N_MENU);
		}
	}
}

static void delete_forum(node_t *n, int a) {
	area_t *ar = &bbs_area[a];
	char line[300], cf[256], what[80];
	int o = snprintf(cf, sizeof(cf), "%s; %s; %u; %u; %s", ar->tag, ar->name, ar->rlevel, ar->wlevel, ar->desc);
	if (ar->topic[0]) snprintf(cf + o, sizeof(cf) - (size_t)o, "; %s", ar->topic);
	snprintf(line, sizeof(line), "%u\t%s", (unsigned)plat_now(), cf);
	tab_add("forums-removed", REMOVED_KEEP, line);
	// a network forum this BBS carries: not carried back in at the next list
	if (ar->topic[0] && !publisher(ar->topic)) drop_add(ar->topic);
	ar->gone = true;
	out_of(a);
	snprintf(what, sizeof(what), "deleted the forum %s (its messages kept)", ar->tag);
	changed(n, what);
}

// A removed forum back: in its old slot if it went while running, else a new one.
static void restore(node_t *n, int i) {
	char *lines[REMOVED_KEEP], l[300], cf[256], tag[AREA_TAG_MAX + 2], what[120];
	int k = tab_load("forums-removed", lines, REMOVED_KEEP);
	bool disk = i >= k;
	int j = k - 1 - i;
	if (disk) {
		if (i - k >= g_ndisk) return;
		utf8_copy(tag, sizeof(tag), g_disk[i - k]);
		snprintf(cf, sizeof(cf), "%s; %s; 0; 10; ", tag, tag);
	} else {
		utf8_copy(l, sizeof(l), lines[j]);
		removed_line_tag(l, tag, sizeof(tag));
		tab_field(l, 1, cf, sizeof(cf));
	}
	int a = area_find(tag);
	if (a > 0 && !bbs_area[a].gone) { keys(n, "A forum here has that tag now: delete or rename it first."); return; }
	// its fields, as forums.cfg has them
	char *f[6] = { 0 };
	int nf = 0;
	f[nf++] = cf;
	for (char *p = cf; *p && nf < 6; p++) if (*p == ';') { *p = 0; f[nf++] = p + 1; }
	for (int x = 0; x < nf; x++) { while (*f[x] == ' ') f[x]++; for (size_t q = strlen(f[x]); q && f[x][q - 1] == ' '; ) f[x][--q] = 0; }
	if (a > 0) { bbs_area[a].gone = false; bbs_area[a].dirty = true; }
	else if ((a = area_append(tag)) < 0) { keys(n, "No room for more forums."); return; }
	area_t *ar = &bbs_area[a];
	if (!disk || !ar->name[0]) {
		cfg_text(ar->name, sizeof(ar->name), nf > 1 && f[1][0] ? f[1] : tag);
		ar->rlevel = (uint8_t)(nf > 2 ? atoi(f[2]) : 0);
		ar->wlevel = (uint8_t)(nf > 3 ? atoi(f[3]) : 10);
		cfg_text(ar->desc, sizeof(ar->desc), nf > 4 ? f[4] : "");
		ar->topic[0] = 0;
		// its topic back, if it is in this BBS's network and no forum has it
		if (nf > 5 && forum_topic_ok(f[5])) {
			char pre[40];
			(void)pre;
			if (bbs_net_of(f[5]) >= 0 && area_of_topic(f[5], false) < 0)
				utf8_copy(ar->topic, sizeof(ar->topic), f[5]);
		}
	}
	if (ar->topic[0]) drop_del(ar->topic);
	if (!disk) tab_drop("forums-removed", REMOVED_KEEP, j);
	snprintf(what, sizeof(what), "brought the forum %s back%s", tag, ar->topic[0] ? ", on the network" : "");
	changed(n, what);
	open_list(n, N_FORUMS);
}

// -- keys --

static void confirm(node_t *n, char what, const char *q);

// T on a local forum: put it on net, as <net>/forum/<tag>?
static void share_ask(node_t *n, int a, const char *net) {
	char q[200];
	snprintf(n->fe.topic, sizeof(n->fe.topic), "%s/forum/%s", net, bbs_area[a].tag);
	if (area_of_topic(n->fe.topic, true) > 0) { keys(n, "Another forum here has that topic."); return; }
	snprintf(q, sizeof(q), "Put %s on %s, as %s?", bbs_area[a].tag, net, n->fe.topic);
	confirm(n, 'S', q);
}

static void confirm(node_t *n, char what, const char *q) {
	char s[240];
	n->fe_confirm = what;
	snprintf(s, sizeof(s), "%.200s |15y/n|07", q);
	set_state(n, n->state == N_NETFORUMS ? N_NETF_CONFIRM : N_FORUM_CONFIRM);
	keys(n, s);
}

static void edit_fields(node_t *n, int a) {
	n->fe_area = a;
	memset(&n->fe, 0, sizeof(n->fe));
	out_cls(n);
	out_title(n, a < 0 ? "A new forum" : "A forum");
	if (a < 0) {
		out_text(n, "  Its tag names its files, and its topic on a network: a-z 0-9 - _, at most 16.");
		out_nl(n);
		out_nl(n);
		field(n, N_FE_TAG, "|15Tag|07: ", AREA_TAG_MAX, false, NULL);
		return;
	}
	area_t *ar = &bbs_area[a];
	utf8_copy(n->fe.tag, sizeof(n->fe.tag), ar->tag);
	out_mci(n, "  |15Tag|07   "); out_text(n, ar->tag);
	if (ar->topic[0]) { out_text(n, "   on the network as "); out_text(n, ar->topic); }
	out_nl(n);
	out_nl(n);
	field(n, N_FE_NAME, "|15Name|07: ", 40, false, ar->name);
}

void forumed_key(node_t *n, uint32_t k) {
	if (n->state == N_FORUM_CONFIRM || n->state == N_NETF_CONFIRM) {
		bool yes = k == 'y' || k == 'Y';
		nstate_t back = n->state == N_FORUM_CONFIRM ? N_FORUMS : N_NETFORUMS;
		set_state(n, back);
		if (!yes) { keys(n, NULL); return; }
		if (back == N_FORUMS) {
			int a = row_area(n->ui_bar);
			if (a < 0) { draw(n); return; }
			area_t *ar = &bbs_area[a];
			char what[140];
			if (n->fe_confirm == 'D') {
				if (writing_in(n, a)) { keys(n, "Someone is writing in it just now -- try again in a moment."); return; }
				delete_forum(n, a);
			} else if (n->fe_confirm == 'L') {
				// local again: its messages stay, its topic goes
				if (!publisher(ar->topic)) drop_add(ar->topic);
				snprintf(what, sizeof(what), "made the forum %s local (was %s)", ar->tag, ar->topic);
				ar->topic[0] = 0;
				ar->dirty = true;
				changed(n, what);
			} else if (n->fe_confirm == 'S') {
				utf8_copy(ar->topic, sizeof(ar->topic), n->fe.topic);
				ar->dirty = true;
				snprintf(what, sizeof(what), "put the forum %s on the network, as %s", ar->tag, ar->topic);
				changed(n, what);
			}
			open_list(n, N_FORUMS);
			return;
		}
		// the network's forums: D drop
		char *lines[NETF_KEEP], l[400], topic[100];
		int c = tab_load("net-forums", lines, NETF_KEEP);
		if (n->ui_bar >= c) { draw(n); return; }
		utf8_copy(l, sizeof(l), lines[n->ui_bar]);
		tab_field(l, 0, topic, sizeof(topic));
		int a = area_of_topic(topic, false);
		if (a > 0) {
			char what[160];
			drop_add(topic);
			bbs_area[a].topic[0] = 0;
			bbs_area[a].dirty = true;
			snprintf(what, sizeof(what), "dropped the network's forum %s (%s is local now)", topic, bbs_area[a].tag);
			changed(n, what);
		}
		open_list(n, N_NETFORUMS);
		return;
	}
	int rows = fe_rows(n), was = n->ui_bar;
	switch (k < 128 ? upper(k) : k) {
	case K_UP: if (n->ui_bar > 0) n->ui_bar--; break;
	case K_DOWN: if (n->ui_bar + 1 < rows) n->ui_bar++; break;
	case K_HOME: case K_PGUP: n->ui_bar = 0; break;
	case K_END: case K_PGDN: n->ui_bar = rows ? rows - 1 : 0; break;
	case 'Q': case K_ESC:
		if (n->state == N_FORUMS) { n->ui_id = 0; sysop_menu(n); }
		else open_list(n, N_FORUMS);
		return;
	default:
		if (n->state == N_FORUMS_GONE) {
			if (k == K_ENTER || upper(k) == 'R') { if (rows) restore(n, n->ui_bar); }
			return;
		}
		if (n->state == N_NETFORUMS) {
			char *lines[NETF_KEEP], l[400], topic[100], name[60], desc[100], what[160];
			int c = tab_load("net-forums", lines, NETF_KEEP);
			if (n->ui_bar >= c) return;
			utf8_copy(l, sizeof(l), lines[n->ui_bar]);
			tab_field(l, 0, topic, sizeof(topic));
			tab_field(l, 1, name, sizeof(name));
			tab_field(l, 2, desc, sizeof(desc));
			int a = area_of_topic(topic, false);
			switch (upper(k)) {
			case 'C':
				if (a > 0) { keys(n, "Carried already."); return; }
				drop_del(topic);
				if ((a = carry(topic, name, desc)) < 0) { keys(n, "No room for more forums."); return; }
				snprintf(what, sizeof(what), "carries the network's forum %s, as %s", topic, bbs_area[a].tag);
				changed(n, what);
				open_list(n, N_NETFORUMS);
				return;
			case 'D':
				if (a < 0) { keys(n, "Not carried here."); return; }
				snprintf(what, sizeof(what), "Drop %s? |15%s|07 stays here, local, with its messages.", topic, bbs_area[a].tag);
				confirm(n, 'D', what);
				return;
			case 'A':
				if (a > 0) { keys(n, "Carried already."); return; }
				utf8_copy(n->fe.topic, sizeof(n->fe.topic), topic);
				out_goto(n, out_rows(n) - 1, 1);
				out_eol(n);
				field(n, N_NF_ATTACH, "|15Attach it to which forum here|07 (its tag): ", AREA_TAG_MAX, false, NULL);
				return;
			}
			return;
		}
		// N_FORUMS
		{
			int a = row_area(n->ui_bar);
			char q[200];
			switch (k == K_ENTER ? 'E' : upper(k)) {
			case 'A':
				if (bbs_nareas >= AREA_MAX) { keys(n, "No room for more forums (a restart makes room from deleted ones)."); return; }
				edit_fields(n, -1);
				return;
			case 'E':
				if (a > 0) edit_fields(n, a);
				return;
			case 'D':
				if (a < 0) return;
				snprintf(q, sizeof(q), "Delete %s? Its messages are kept: |15R|07 brings it back.", bbs_area[a].tag);
				confirm(n, 'D', q);
				return;
			case 'T':
				if (a < 0) return;
				if (bbs_area[a].topic[0]) {
					snprintf(q, sizeof(q), "Make %s local? Its messages stay here.", bbs_area[a].tag);
					confirm(n, 'L', q);
				} else if (!bbs_nnets) keys(n, "This BBS is in no network: Sysop, Network joins or starts one.");
				else if (!fed_published()) keys(n, "Only a network's publisher adds forums to it: N attaches one of its forums here.");
				else if (fed_published() == 1) share_ask(n, a, fed_published_net(0));
				else {
					// which of the networks this BBS publishes
					char pr[160];
					int o = snprintf(pr, sizeof(pr), "|15On which network|07 (");
					for (int i = 0; i < fed_published(); i++) o += snprintf(pr + o, sizeof(pr) - (size_t)o, "%s%s", i ? ", " : "", fed_published_net(i));
					snprintf(pr + o, sizeof(pr) - (size_t)o, "): ");
					n->fe_area = a;
					out_goto(n, out_rows(n) - 1, 1);
					out_eol(n);
					field(n, N_FE_NET, pr, 32, false, fed_published_net(0));
				}
				return;
			case 'R':
				open_list(n, N_FORUMS_GONE);
				return;
			case 'N':
				if (bbs_nnets <= fed_published()) return;
				open_list(n, N_NETFORUMS);
				return;
			case '[': case ']': {
				if (a < 0) return;
				int b = -1;
				if (k == '[') { for (int x = a - 1; x >= 1; x--) if (!bbs_area[x].gone) { b = x; break; } }
				else for (int x = a + 1; x < bbs_nareas; x++) if (!bbs_area[x].gone) { b = x; break; }
				if (b < 0) return;
				areas_swap(a, b);
				n->ui_bar += k == '[' ? -1 : 1;
				changed(n, "moved a forum");
				draw(n);
				return;
			}
			}
			return;
		}
	}
	if (was == n->ui_bar) return;
	int p = page(n);
	if (!n->ansi || n->ui_bar < n->ui_row || n->ui_bar >= n->ui_row + p) { draw(n); return; }
	draw_row(n, was);
	draw_row(n, n->ui_bar);
	out_goto(n, out_rows(n), out_cols(n) - 1);
}

// -- fields --

static bool level(const char *s, uint8_t *out) {
	char *e;
	long v = strtol(s, &e, 10);
	if (!*s || *e || v < 0 || v > 255) return false;
	*out = (uint8_t)v;
	return true;
}

void forumed_field(node_t *n) {
	char v[100], what[200];
	cfg_text(v, sizeof(v), n->field);
	switch (n->state) {
	case N_FE_TAG:
		if (!v[0]) { open_list(n, N_FORUMS); return; }
		for (char *c = v; *c; c++) if (*c >= 'A' && *c <= 'Z') *c = (char)(*c + 32);
		if (!forum_tag_ok(v) || !strcmp(v, "mail")) {
			out_mci(n, "|12a-z 0-9 - _, at most 16, and not 'mail'.|07\r\n");
			field(n, N_FE_TAG, "|15Tag|07: ", AREA_TAG_MAX, false, NULL);
			return;
		}
		if (!tag_free(v)) {
			int a = area_find(v);
			out_mci(n, a > 0 && !bbs_area[a].gone ? "|12A forum here has that tag.|07\r\n" :
				"|12A removed forum had that tag|07 -- R on the list brings it back, with its messages.\r\n");
			field(n, N_FE_TAG, "|15Tag|07: ", AREA_TAG_MAX, false, NULL);
			return;
		}
		utf8_copy(n->fe.tag, sizeof(n->fe.tag), v);
		field(n, N_FE_NAME, "|15Name|07 (Enter: the tag): ", 40, false, NULL);
		return;
	case N_FE_NAME:
		// nothing typed: the name it had, or (a new one) its tag
		utf8_copy(n->fe.name, sizeof(n->fe.name), v[0] ? v : n->fe_area > 0 ? bbs_area[n->fe_area].name : n->fe.tag);
		field(n, N_FE_DESC, "|15Description|07: ", 70, false, n->fe_area > 0 ? bbs_area[n->fe_area].desc : NULL);
		return;
	case N_FE_DESC: {
		char pre[8];
		utf8_copy(n->fe.desc, sizeof(n->fe.desc), v);
		snprintf(pre, sizeof(pre), "%u", n->fe_area > 0 ? bbs_area[n->fe_area].rlevel : 0);
		field(n, N_FE_READ, "|15Level to read|07 (0-255): ", 3, false, pre);
		return;
	}
	case N_FE_READ: {
		char pre[8];
		if (!level(v, &n->fe.r)) { field(n, N_FE_READ, "|15Level to read|07 (0-255): ", 3, false, "0"); return; }
		snprintf(pre, sizeof(pre), "%u", n->fe_area > 0 ? bbs_area[n->fe_area].wlevel : 10);
		field(n, N_FE_WRITE, "|15Level to write|07 (0-255): ", 3, false, pre);
		return;
	}
	case N_FE_WRITE: {
		if (!level(v, &n->fe.w)) { field(n, N_FE_WRITE, "|15Level to write|07 (0-255): ", 3, false, "10"); return; }
		int a = n->fe_area;
		if (a < 0) {
			if (!tag_free(n->fe.tag) || (a = area_append(n->fe.tag)) < 0) { out_mci(n, "|12Not added.|07\r\n"); anykey(n, N_SYSOP); return; }
			snprintf(what, sizeof(what), "added the forum %s", n->fe.tag);
		} else snprintf(what, sizeof(what), "changed the forum %s", bbs_area[a].tag);
		area_t *ar = &bbs_area[a];
		utf8_copy(ar->name, sizeof(ar->name), n->fe.name);
		utf8_copy(ar->desc, sizeof(ar->desc), n->fe.desc);
		ar->rlevel = n->fe.r;
		ar->wlevel = n->fe.w;
		ar->dirty = true;
		changed(n, what);
		open_list(n, N_FORUMS);
		return;
	}
	case N_FE_NET: {
		set_state(n, N_FORUMS);
		draw(n);
		if (!v[0]) return;
		if (!fed_publisher_of(v)) { keys(n, "This BBS does not publish a network by that name."); return; }
		int bar = -1;
		for (int i = 0; i < fe_rows(n); i++) if (row_area(i) == n->fe_area) bar = i;
		if (bar >= 0) n->ui_bar = bar;
		share_ask(n, n->fe_area, v);
		return;
	}
	case N_NF_ATTACH: {
		if (!v[0]) { open_list(n, N_NETFORUMS); return; }
		int a = area_find(v);
		if (a <= 0 || bbs_area[a].gone) { open_list(n, N_NETFORUMS); keys(n, "No forum here has that tag."); return; }
		if (bbs_area[a].topic[0]) { open_list(n, N_NETFORUMS); keys(n, "That forum is on the network already."); return; }
		utf8_copy(bbs_area[a].topic, sizeof(bbs_area[a].topic), n->fe.topic);
		bbs_area[a].dirty = true;
		drop_del(n->fe.topic);
		snprintf(what, sizeof(what), "attached %s to the network's forum %s", bbs_area[a].tag, n->fe.topic);
		changed(n, what);
		open_list(n, N_NETFORUMS);
		return;
	}
	default:
		return;
	}
}
