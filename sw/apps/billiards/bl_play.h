#ifndef BL_PLAY_H
#define BL_PLAY_H

/*
 * Zeitlos billiards -- a session at the table.
 *
 * Everything between the player's hands and the physics: the aim, the
 * power, where the tip meets the ball, the cue's elevation; the shot,
 * computed ahead and shown frame by frame; replay and undo; ball in
 * hand; the calls and declarations the rules ask for; the rules'
 * choices; the game (bl_game.h). Keys and pad buttons come in here
 * directly; the pointer comes through the view (bl_view.c), which
 * knows where on the screen the table is.
 *
 * -- a shot is computed ahead --
 *
 * Everything a shot will do is decided when the tip meets the ball. So
 * when the player shoots, the physics runs half a second of it at once
 * (the break's contact with the rack, the heaviest moment of all, is in
 * that half second) and keeps running a few frames ahead of what is
 * shown, in a ring of frames. A frame of the physics that takes longer
 * than a frame of the screen is never seen as a stall. And since the
 * physics is the same every time, a replay is the shot run again from
 * the table as it was.
 *
 * No I/O, no Zeitlos header beyond the key codes' numbers (which are
 * written out here, as chess's input.c does).
 */

#include <stdbool.h>

#include "bl_phys.h"
#include "bl_game.h"
#include "bl_aim.h"
#include "bl_report.h"
#include "bl_ai.h"

/* where the session is */
enum {
	BL_ST_AIM,              /* aiming: the cue at the ball */
	BL_ST_RUN,              /* a shot is being shown */
	BL_ST_PLACE,            /* ball in hand: putting the cue ball down */
};

/* how much the aim aids show */
enum { BL_AIDS_FULL, BL_AIDS_NORMAL, BL_AIDS_PRO, BL_AIDS_COUNT };

#define BL_RING      64         /* frames computed ahead, at most */
#define BL_LEAD      30         /* computed at once when the shot is taken */
#define BL_REFILL    3          /* computed a frame while it is shown */
#define BL_STROKE    8          /* frames of the cue going through before the balls move */
#define BL_ELEV_MAX  70         /* degrees */
#define BL_TIP_MAX   39322      /* 0.6 R (Q16): past 0.55 R is a miscue */

/* a frame of a shot: where every ball is, and the events up to it */
typedef struct {
	bl_q16 x[BL_MAX_BALLS], y[BL_MAX_BALLS];
	uint32_t off;           /* bit i: ball i is down */
	uint16_t ev;            /* sim->nev after this frame */
} bl_frame_t;

/* a sound the app should make */
enum { BL_SND_STRIKE, BL_SND_BALL, BL_SND_CUSHION, BL_SND_POCKET, BL_SND_MISCUE };
typedef struct {
	uint8_t type;
	uint8_t level;          /* 0 soft .. 2 loud */
	int8_t pan;             /* -127 left .. 127 right */
} bl_sound_t;

#define BL_SOUNDS 4

typedef struct {
	bl_table_t tab;
	bl_game_t g, g_before;
	bl_sim_t live;          /* the table at rest */
	bl_sim_t run;           /* the shot being shown */
	bl_sim_t before;        /* the table before the last shot */
	bl_report_t rep;        /* what the shot being run did, for the rules */
	bl_opts_t opts;         /* the next match's options */
	bl_cue_t last_cue;
	bool have_last;
	bool replaying;
	int state, after_state;

	/* the cue */
	bl_angle aim;
	int power;              /* 0..BL_POWER_MAX */
	bl_q16 side, height;    /* the tip, fraction of R */
	int elev;               /* degrees */
	int pull;               /* the cue drawn back, 0..BL_POWER_MAX (a mouse stroke) */
	int stroke;             /* frames of the cue's stroke left to show */
	bl_aim_t ac;            /* what the aim aids show */

	/* the call (8-ball): the ball the aim meets, and a pocket -- the one
	 * its line runs to, unless the player chose one */
	int call_ball, call_pocket;
	bool call_manual;
	int opt_sel;            /* the option picked of a choice the rules give */

	/* the computer: who[k] is 0 for a person in seat k, else its level */
	int who[2];
	int ai_level;           /* the level a computer seat takes */
	bl_ai_t ai;
	int ai_phase;           /* BL_AIP_* */
	int ai_frames;          /* frames in this phase */
	bl_angle ai_from;       /* the aim as it was, swinging to the computer's */
	uint32_t ai_rng;

	/* what is shown */
	bl_q16 dx[BL_MAX_BALLS], dy[BL_MAX_BALLS];
	uint32_t doff;
	bl_frame_t ring[BL_RING];
	int ring_head, ring_n;
	int ev_shown;
	uint32_t frames;        /* frames of the shot shown */

	/* settings */
	int aids;               /* BL_AIDS_* */
	bool loupe;             /* the loupe shows while aiming, on the screen face */
	bool loupe_desk;        /* ... on the desktop face (bigger balls: off at first) */
	bool desk;              /* the desktop face is showing: Tab is its loupe's */
	bool loupe_at;          /* held at a point (the right mouse button) */
	bl_q16 lx, ly;          /* that point */
	int pad_held;           /* frames a pad direction has been held */

	/* for the app: what to say, sounds to make, whether the table changed */
	char say[64];
	bl_sound_t snd[BL_SOUNDS];
	int nsnd;
	bool relayout;          /* the table changed: lay the view out again */
	uint32_t seed;
} bl_play_t;

/* what the computer is doing */
enum { BL_AIP_IDLE, BL_AIP_THINK, BL_AIP_AIM, BL_AIP_HOLD, BL_AIP_CHOOSE, BL_AIP_NEXT };

#define BL_AI_STEPS     48      /* physics steps of thinking a call of bl_play_think() */
#define BL_AI_PATIENCE  180     /* frames of thinking before it settles for the best so far */

/* A session: 8-ball on the 9 ft table, or a game and table of your choice */
void bl_play_init(bl_play_t *p, uint32_t seed);
void bl_play_new(bl_play_t *p, int game, int table, uint32_t seed);

/* Keys: a key code (zkbd.h's) and the modifiers held */
void bl_play_key(bl_play_t *p, uint32_t sym, int mods);

/* The gamepad: the AR_BTN_* bits held now, and those just pressed. Once a frame. */
void bl_play_pad(bl_play_t *p, uint32_t held, uint32_t pressed);

/* One frame of the screen: a shot shown on by a frame, the stroke
 * drawn. True while a shot is being shown. */
bool bl_play_frame(bl_play_t *p);

/* The computer's thinking, a step at a time: once a pass of the app's
 * loop (not per frame -- the loop may run several frames at once). True
 * while it thinks. */
bool bl_play_think(bl_play_t *p);

/* Is it the computer's turn (to shoot, place or choose)? */
bool bl_play_ai_turn(const bl_play_t *p);

/* Who plays: 'i' cycles you v computer, two players, computer v
 * computer, computer v you; 'l' the computer's level */
void bl_play_cycle_players(bl_play_t *p);
void bl_play_cycle_level(bl_play_t *p);

/* -- what the keys, pad and pointer do -- */

void bl_play_turn(bl_play_t *p, int32_t delta);         /* aim, in bl_angle units */
void bl_play_aim_at(bl_play_t *p, bl_q16 x, bl_q16 y);  /* aim at a point on the table */
void bl_play_set_power(bl_play_t *p, int power);
void bl_play_set_tip(bl_play_t *p, bl_q16 side, bl_q16 height);
void bl_play_set_elev(bl_play_t *p, int deg);
void bl_play_shoot(bl_play_t *p);
void bl_play_skip(bl_play_t *p);                        /* the shot to its end, at once */
void bl_play_replay(bl_play_t *p);
void bl_play_undo(bl_play_t *p);
void bl_play_hand_to(bl_play_t *p, bl_q16 x, bl_q16 y); /* move the cue ball in hand */
void bl_play_hand_place(bl_play_t *p);
void bl_play_cycle_table(bl_play_t *p);
void bl_play_cycle_game(bl_play_t *p);
void bl_play_call_pocket(bl_play_t *p, int k);          /* call pocket k (-1: the next one) */
void bl_play_declare(bl_play_t *p);                     /* push out (9-ball), safety (8-ball): on, off */
void bl_play_choose(bl_play_t *p, int k);               /* option k of a choice */
void bl_play_next_rack(bl_play_t *p);
void bl_play_cycle_option(bl_play_t *p, int which);     /* 'm' race, 'b' break rule, 'o' calls / three-ball */

/* the ball speed a power gives, mm/s (Q16) */
bl_q16 bl_play_speed(const bl_play_t *p, int power);

/* where the aim aids point now (after any change) */
void bl_play_update_aim(bl_play_t *p);

/* The help text, for F1 */
const char *bl_play_help(void);

#endif
