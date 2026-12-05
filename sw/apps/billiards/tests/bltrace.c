/*
 * Zeitlos billiards -- shots drawn as pictures, to look at.
 *
 * Each scenario plays a shot with the real physics and writes an SVG
 * of the table from above: the cushion as the physics sees it (noses,
 * facings, rounded points, the fall circles dashed), every ball's
 * path, where it started (faint) and stopped, and a dot at every
 * contact. `make trace` writes an SVG per scenario to tests/out.
 *
 *   bltrace outdir [scenario]
 *
 * Scenarios: break, stun, draw, follow, cut, swerve, masse, side,
 * kick, snooker, carom, pockets -- or all of them.
 */

#include <string.h>
#include "bl_test.h"

#define MAXPTS 4000

static bl_table_t tabs[BL_TABLE_COUNT];
static bl_sim_t sim;
static float path_x[BL_MAX_BALLS][MAXPTS], path_y[BL_MAX_BALLS][MAXPTS];
static int npts[BL_MAX_BALLS];
static float start_x[BL_MAX_BALLS], start_y[BL_MAX_BALLS];

static const char *colours[] = {
	"#f4f4f0", "#e8c020", "#2050c0", "#d02020", "#6020a0", "#e07020", "#108040",
	"#802020", "#111111", "#e8c020", "#2050c0", "#d02020", "#6020a0", "#e07020",
	"#108040", "#802020", "#d02020", "#d02020", "#d02020", "#d02020", "#d02020",
	"#d02020", "#d02020", "#d02020",
};

static void record_start(void)
{
	int i;

	for (i = 0; i < sim.n; i++) {
		start_x[i] = (float)mm(sim.b[i].x);
		start_y[i] = (float)mm(sim.b[i].y);
		path_x[i][0] = start_x[i];
		path_y[i][0] = start_y[i];
		npts[i] = sim.b[i].state == BL_OFF ? 0 : 1;
	}
}

static void play(void)
{
	int i;

	while (sim.moving && sim.t < 60 * BL_SEC) {
		bl_advance(&sim, BL_SEC / 240);
		for (i = 0; i < sim.n; i++) {
			if (sim.b[i].state == BL_OFF || npts[i] >= MAXPTS || npts[i] == 0)
				continue;
			path_x[i][npts[i]] = (float)mm(sim.b[i].x);
			path_y[i][npts[i]] = (float)mm(sim.b[i].y);
			npts[i]++;
		}
	}
}

static void svg(const char *dir, const char *name, const char *title)
{
	const bl_table_t *t = sim.tab;
	char path[512];
	FILE *f;
	double rw = mm(t->rail_width), W = mm(t->w), H = mm(t->h), R = mm(t->k.r);
	int i, k;

	snprintf(path, sizeof path, "%s/%s.svg", dir, name);
	f = fopen(path, "w");
	if (!f) {
		perror(path);
		exit(1);
	}
	/* y up: flip */
	fprintf(f, "<svg xmlns='http://www.w3.org/2000/svg' viewBox='%.0f %.0f %.0f %.0f' "
		"width='%.0f' height='%.0f'>\n", -rw, -rw - 40, W + 2 * rw, H + 2 * rw + 40,
		(W + 2 * rw) / 3, (H + 2 * rw + 40) / 3);
	fprintf(f, "<text x='0' y='%.0f' font-family='sans-serif' font-size='28'>%s</text>\n", -rw - 8, title);
	fprintf(f, "<g transform='translate(0 %.0f) scale(1 -1)'>\n", H);
	fprintf(f, "<rect x='%.0f' y='%.0f' width='%.0f' height='%.0f' fill='#6b4423'/>\n", -rw, -rw, W + 2 * rw, H + 2 * rw);
	fprintf(f, "<rect x='0' y='0' width='%.1f' height='%.1f' fill='#1f6f3f'/>\n", W, H);
	for (k = 0; k < t->npockets; k++)
		fprintf(f, "<circle cx='%.1f' cy='%.1f' r='%.1f' fill='#111'/>\n",
			mm(t->pocket[k].x), mm(t->pocket[k].y), mm(t->pocket[k].r));
	for (k = 0; k < t->nsegs; k++) {
		const bl_seg_t *s = &t->seg[k];
		double x0 = mm(s->x0), y0 = mm(s->y0);
		double x1 = x0 + mm(s->len) * s->tx / 1073741824.0, y1 = y0 + mm(s->len) * s->ty / 1073741824.0;

		fprintf(f, "<line x1='%.2f' y1='%.2f' x2='%.2f' y2='%.2f' stroke='#9fd' stroke-width='2'/>\n",
			x0, y0, x1, y1);
	}
	for (k = 0; k < t->ncircs; k++)
		fprintf(f, "<circle cx='%.2f' cy='%.2f' r='%.2f' fill='none' stroke='#9fd' stroke-width='1.5'/>\n",
			mm(t->circ[k].x), mm(t->circ[k].y), mm(t->circ[k].r));
	for (k = 0; k < t->npockets; k++)
		fprintf(f, "<circle cx='%.1f' cy='%.1f' r='%.1f' fill='none' stroke='#fa0' stroke-dasharray='6 4'/>\n",
			mm(t->pocket[k].x), mm(t->pocket[k].y), mm(t->pocket[k].r));
	if (t->head_x)
		fprintf(f, "<line x1='%.1f' y1='0' x2='%.1f' y2='%.1f' stroke='#4a9a6a' stroke-width='2'/>\n",
			mm(t->head_x), mm(t->head_x), H);
	if (t->d_r)
		fprintf(f, "<path d='M %.1f %.1f A %.1f %.1f 0 0 0 %.1f %.1f' fill='none' stroke='#4a9a6a' stroke-width='2'/>\n",
			mm(t->head_x), H / 2 + mm(t->d_r), mm(t->d_r), mm(t->d_r), mm(t->head_x), H / 2 - mm(t->d_r));

	for (i = 0; i < sim.n; i++) {
		if (npts[i] == 0)
			continue;
		fprintf(f, "<circle cx='%.1f' cy='%.1f' r='%.1f' fill='%s' opacity='0.3'/>\n",
			start_x[i], start_y[i], R, colours[i % 24]);
		fprintf(f, "<polyline fill='none' stroke='%s' stroke-width='3' points='", colours[i % 24]);
		for (k = 0; k < npts[i]; k++)
			fprintf(f, "%.1f,%.1f ", path_x[i][k], path_y[i][k]);
		fprintf(f, "'/>\n");
		if (sim.b[i].state != BL_OFF)
			fprintf(f, "<circle cx='%.1f' cy='%.1f' r='%.1f' fill='%s' stroke='#000' stroke-width='1.5'/>\n",
				mm(sim.b[i].x), mm(sim.b[i].y), R, colours[i % 24]);
	}
	fprintf(f, "</g>\n</svg>\n");
	fclose(f);
	printf("%s: %s -- %d events, %.2f s to rest\n", path, title, sim.nev, sec(sim.t));
}

static void table(int kind, int n)
{
	bl_sim_init(&sim, &tabs[kind], n);
}

static void place_mm(int i, double x, double y)
{
	bl_place(&sim, i, (bl_q16)llround(x * 65536), (bl_q16)llround(y * 65536));
}

static int run(const char *dir, const char *which)
{
	int all = !which || !strcmp(which, "all"), done = 0;
	const bl_table_t *p = &tabs[BL_TABLE_POOL9];
	double W = mm(p->w), H = mm(p->h), R = mm(p->k.r);

#define SCEN(nm) if ((all || !strcmp(which, nm)) && ++done)

	SCEN("break") {
		bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX];
		int n = bl_rack_shape(p, BL_RACK_TRIANGLE15, p->foot_x, p->h / 2, 1, px, py), i;

		table(BL_TABLE_POOL9, n + 1);
		bl_place(&sim, 0, p->head_x, p->h / 2 - BL_MM(150));
		for (i = 0; i < n; i++)
			bl_place(&sim, i + 1, px[i], py[i]);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 11000), deg_of(mm(px[0] - sim.b[0].x), mm(py[0] - sim.b[0].y)), 0, -0.1, 0));
		play();
		svg(dir, "break", "8-ball break, 11 m/s, from 150 mm right of centre");
	}
	SCEN("stun") {
		table(BL_TABLE_POOL9, 2);
		place_mm(0, 700, H / 2);
		place_mm(1, 1300, H / 2);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 1600), 0, 0, -0.12, 0));
		play();
		svg(dir, "stun", "stun: 1.6 m/s, a little below centre, full ball: the cue ball stops dead");
	}
	SCEN("draw") {
		table(BL_TABLE_POOL9, 2);
		place_mm(0, 700, H / 2);
		place_mm(1, 1300, H / 2 + 2 * R * 0.3);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 3000), 0, 0, -0.5, 0));
		play();
		svg(dir, "draw", "draw: 3 m/s, half a tip low, 3/4-ball cut");
	}
	SCEN("follow") {
		table(BL_TABLE_POOL9, 2);
		place_mm(0, 700, H / 2);
		place_mm(1, 1300, H / 2 + 2 * R * 0.3);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 3000), 0, 0, 0.5, 0));
		play();
		svg(dir, "follow", "follow: 3 m/s, half a tip high, 3/4-ball cut");
	}
	SCEN("cut") {
		int k;

		/* a fan of cuts, stun and rolling, the cue ball's tangent and 30-degree lines */
		for (k = 0; k < 2; k++) {
			table(BL_TABLE_POOL9, 2);
			place_mm(0, 600, H / 2);
			place_mm(1, 1400, H / 2 + R);
			record_start();
			strike(&sim, 0, cue_of(cue_for(p, 1800), 0, 0, k ? 0.4 : -0.2, 0));
			play();
			svg(dir, k ? "cut_roll" : "cut_stun", k ? "half-ball, rolling: the 30-degree rule"
				: "half-ball, stun: the 90-degree rule");
		}
	}
	SCEN("swerve") {
		table(BL_TABLE_POOL9, 1);
		place_mm(0, 300, H / 2 - 200);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 2500), 10, -0.45, 0.1, 20));
		play();
		svg(dir, "swerve", "swerve: cue raised 20 degrees, left side");
	}
	SCEN("masse") {
		table(BL_TABLE_POOL9, 1);
		place_mm(0, 600, H / 2 - 250);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 2500), 60, 0.45, 0.0, 65));
		play();
		svg(dir, "masse", "masse: cue at 65 degrees, right of centre");
	}
	SCEN("side") {
		int k;

		/* into the far cushion at 30 degrees with no side, running and check side */
		for (k = 0; k < 3; k++) {
			static const char *nm[] = { "side_none", "side_running", "side_check" };
			static const double sd[] = { 0, -0.45, 0.45 };

			table(BL_TABLE_POOL9, 1);
			place_mm(0, W - 700, 300);
			record_start();
			strike(&sim, 0, cue_of(cue_for(p, 2200), 30, sd[k], 0.2, 0));
			play();
			svg(dir, nm[k], k == 0 ? "30 degrees into the cushion, no side" :
				k == 1 ? "the same with running side" : "the same with check side");
		}
	}
	SCEN("kick") {
		table(BL_TABLE_POOL9, 1);
		place_mm(0, 400, 300);
		record_start();
		strike(&sim, 0, cue_of(cue_for(p, 4500), 26, 0, 0.3, 0));
		play();
		svg(dir, "kick", "a long shot round the table");
	}
	SCEN("pockets") {
		int k;

		/* fifteen separate shots drawn on one table: run each alone */
		{
			static float px[15][MAXPTS], py[15][MAXPTS];
			int np[15], i;

			for (k = 0; k < 15; k++) {
				table(BL_TABLE_POOL9, 1);
				place_mm(0, W - 700, H - 700);
				record_start();
				strike(&sim, 0, cue_of(cue_for(p, 1500), 45 + (k - 7) * 0.8, 0, 0.4, 0));
				play();
				np[k] = npts[0];
				for (i = 0; i < npts[0]; i++) {
					px[k][i] = path_x[0][i];
					py[k][i] = path_y[0][i];
				}
			}
			table(BL_TABLE_POOL9, 15);
			for (k = 0; k < 15; k++) {
				npts[k] = np[k];
				for (i = 0; i < np[k]; i++) {
					path_x[k][i] = px[k][i];
					path_y[k][i] = py[k][i];
				}
				start_x[k] = (float)(W - 700);
				start_y[k] = (float)(H - 700);
				sim.b[k].state = BL_OFF;
			}
			svg(dir, "pockets", "15 shots at the corner, 45 degrees +- 5.6: which go in");
		}
	}
	SCEN("snooker") {
		const bl_table_t *s = &tabs[BL_TABLE_SNOOKER];
		bl_q16 px[BL_RACK_MAX], py[BL_RACK_MAX], sx[6], sy[6];
		int n, i;

		bl_snooker_spots(s, sx, sy);
		n = bl_rack_shape(s, BL_RACK_SNOOKER15, sx[4] + 2 * s->k.r + BL_MM(1), s->h / 2, 3, px, py);
		table(BL_TABLE_SNOOKER, 22);
		bl_place(&sim, 0, s->head_x - BL_MM(100), s->h / 2 + BL_MM(200));
		for (i = 0; i < 6; i++)
			bl_place(&sim, 1 + i, sx[i], sy[i]);
		for (i = 0; i < n; i++)
			bl_place(&sim, 7 + i, px[i], py[i]);
		record_start();
		/* the usual break-off: thin off the side of the pack */
		strike(&sim, 0, cue_of(cue_for(s, 3800),
			deg_of(mm(px[n - 1] - sim.b[0].x), mm(py[n - 1] + s->k.r * 2 - sim.b[0].y)), 0.2, 0.1, 0));
		play();
		svg(dir, "snooker", "snooker break-off, thin off the end of the pack");
	}
	SCEN("carom") {
		const bl_table_t *c = &tabs[BL_TABLE_CAROM];

		table(BL_TABLE_CAROM, 3);
		place_mm(0, mm(c->w) / 4, mm(c->h) / 2 - 180);
		place_mm(1, mm(c->w) / 4, mm(c->h) / 2);
		place_mm(2, mm(c->w) * 3 / 4, mm(c->h) / 2);
		record_start();
		strike(&sim, 0, cue_of(cue_for(c, 4000), 70, 0.4, 0.2, 0));
		play();
		svg(dir, "carom", "carom: off the red, round the table");
	}
	return done;
}

int main(int argc, char **argv)
{
	int k;

	if (argc < 2) {
		fprintf(stderr, "usage: bltrace outdir [scenario]\n");
		return 2;
	}
	for (k = 0; k < BL_TABLE_COUNT; k++)
		bl_table_build(&tabs[k], k);
	if (!run(argv[1], argc > 2 ? argv[2] : NULL)) {
		fprintf(stderr, "bltrace: no scenario %s\n", argv[2]);
		return 2;
	}
	return 0;
}
