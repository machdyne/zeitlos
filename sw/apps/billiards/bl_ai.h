#ifndef BL_AI_H
#define BL_AI_H

/*
 * Zeitlos billiards -- the computer player.
 *
 * It plays with the physics and the rules the players do. For a shot it
 *
 *   1. finds candidates by geometry: pots (the ghost ball, clear paths,
 *      a cut that can be made), banks and combinations at the higher
 *      levels, kicks off a rail when no legal ball can be hit straight,
 *      safeties; with ball in hand, places to put the cue ball first;
 *   2. plays each one, at a few speeds and spins, on a copy of the table
 *      (bl_report_shot) and has the rules judge it (bl_game_after on a
 *      copy of the game);
 *   3. scores it: the rack won or lost, a foul, a ball potted -- weighed
 *      by the chance of potting it -- and then the shot that leaves:
 *      for itself (position) or for the other player (safety);
 *   4. at the higher levels plays the best few again with its own error
 *      (the noise below) and takes the best on average.
 *
 * The rules' choices (the 8 on the break, after a push out ...) it makes
 * from how the table lies. And it shoots with its level's error in the
 * aim, the speed and the tip: bl_ai_noise().
 *
 * Thinking takes many physics runs -- on Lakritz up to a few seconds --
 * so it is done a little at a time: bl_ai_step() with a budget of
 * physics steps, once a frame, until it says it is done.
 *
 * Deterministic: the same table, level and seed give the same move.
 * No I/O, no Zeitlos header.
 */

#include <stdbool.h>

#include "bl_game.h"
#include "bl_aim.h"
#include "bl_report.h"

#define BL_AI_LEVELS 8
#define BL_AI_CANDS  96
#define BL_AI_PLACES 4

/* what the AI does */
enum { BL_AI_SHOT, BL_AI_CHOOSE };

/* candidates' kinds */
enum { BL_AK_POT, BL_AK_BANK, BL_AK_COMBO, BL_AK_KICK, BL_AK_SAFE, BL_AK_PUSH, BL_AK_BREAK };

typedef struct {
	int kind;               /* BL_AI_* */
	int option;             /* BL_AI_CHOOSE: the index of the option taken */
	bool place;             /* ball in hand: put the cue ball at (px, py) first */
	bl_q16 px, py;
	bl_angle aim;           /* the shot, as meant */
	int power;              /* 0..BL_POWER_MAX */
	bl_q16 side, height;    /* the tip, fraction of R (Q16) */
	int elev;               /* degrees */
	int call_ball, call_pocket;     /* 8-ball's call, or -1 */
	bool push, safety;      /* declared */
	int what;               /* BL_AK_* */
	int32_t value;          /* how good it looked */
} bl_ai_move_t;

typedef struct {
	int8_t kind, ball, pocket, via, place;
	bl_angle aim;
	int16_t power;
	bl_q16 side, height;
	bl_q16 tx, ty;          /* where its object ball should go */
	int32_t ease;           /* geometry's guess, 0..1000 */
	int32_t tol;            /* how far off the aim may be, thousandths of a degree */
	int32_t value;          /* after the physics */
	int32_t sum;            /* robustness: the noisy runs' values, summed (in 1/16) */
	int16_t runs;
	bool done;
} bl_ai_cand_t;

typedef struct {
	int level;              /* 1..8 */
	int me;                 /* the player it plays for */
	uint32_t rng;
	bl_game_t g;            /* the game as it is */
	bl_sim_t base;          /* the table as it is */
	bl_sim_t trial;         /* a candidate being played */
	bl_report_t rep;

	int nplace;
	bl_q16 placex[BL_AI_PLACES], placey[BL_AI_PLACES];

	bl_ai_cand_t cand[BL_AI_CANDS];
	int ncand;

	int phase;              /* where the thinking is */
	int ci;                 /* the candidate being played */
	int run, rob_counted;   /* robustness: which noisy run, and those counted */
	int rob[4], nrob;       /* the candidates played again */
	bool trying;            /* a trial is running */
	bl_ai_cand_t now;       /* what the trial plays (with noise, for robustness) */

	bl_ai_move_t move;      /* the answer */
	bool done;
	bool hurry;             /* bl_ai_hurry(): the best found so far */

	/* what it cost */
	uint32_t trials, steps;
} bl_ai_t;

/* Begins thinking about what player `me` does next in game g on the
 * table `live`, at `level` (1..8). */
void bl_ai_start(bl_ai_t *ai, const bl_game_t *g, const bl_sim_t *live, int level, uint32_t seed);

/* Thinks on, for about `steps` physics steps (0: no limit). True when
 * the answer is in ai->move. */
bool bl_ai_step(bl_ai_t *ai, uint32_t steps);

/* Enough thinking: the best found so far, once the run under way is
 * done (bl_ai_step then finishes soon) */
void bl_ai_hurry(bl_ai_t *ai);

/* The level's error, added to a shot as it is played */
void bl_ai_noise(int level, uint32_t *rng, bl_ai_move_t *m);

/* How easy the easiest pot is for the player whose turn it is in g
 * (0..1000), by geometry alone; with ball in hand, from the best place */
int32_t bl_ai_ease(const bl_game_t *g, const bl_sim_t *sim);

#endif
