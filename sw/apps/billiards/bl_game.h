#ifndef BL_GAME_H
#define BL_GAME_H

/*
 * Zeitlos billiards -- the games: the balls on a table, the racks, the
 * rules, the match.
 *
 * A game is the balls it uses and what each is (its number, colour and
 * kind), where they start, and a rules module that judges every shot
 * from its report (bl_report.h) alone: practice, 8-ball and 9-ball, by
 * the WPA's Rules of Play (2025-09-15). See docs/billiards_rules.md.
 *
 * After a shot the game says what happened (msg), whose turn it is,
 * whether the cue ball is in hand, and when the rules give a player a
 * choice (the 8 on the break, after a push out, ...) it waits for it:
 * `choice` is set, `chooser` is who decides, opt[] the options, and
 * bl_game_choose() takes the answer.
 *
 * No I/O, no Zeitlos header.
 */

#include <stdbool.h>

#include "bl_phys.h"
#include "bl_rack.h"
#include "bl_report.h"

/* games */
enum {
	BL_GAME_PRACTICE,       /* one player, any table */
	BL_GAME_8BALL,          /* two players, WPA 8-ball */
	BL_GAME_9BALL,          /* two players, WPA 9-ball */
	BL_GAME_COUNT
};

/* what a ball is */
enum {
	BL_K_CUE,               /* the cue ball (white) */
	BL_K_SOLID,             /* pool 1-7 */
	BL_K_STRIPE,            /* pool 9-15 */
	BL_K_EIGHT,             /* pool 8 */
	BL_K_RED,               /* snooker red */
	BL_K_COLOUR,            /* snooker yellow..black */
	BL_K_OBJECT,            /* carom: the other white (yellow) and the red */
};

/* ball colours (bl_view.h's palette roles 4..11) */
enum {
	BL_BC_WHITE = 4, BL_BC_YELLOW, BL_BC_BLUE, BL_BC_RED, BL_BC_PURPLE,
	BL_BC_ORANGE, BL_BC_GREEN, BL_BC_MAROON,
	BL_BC_BLACK = 0,
	BL_BC_PINK = BL_BC_PURPLE,      /* snooker's palette puts pink there */
	BL_BC_BROWN = BL_BC_MAROON,     /* and brown here */
};

typedef struct {
	uint8_t num;            /* pool 0-15; snooker 1 red, 2-7 the colours; carom 0-2 */
	uint8_t kind;           /* BL_K_* */
	uint8_t colour;         /* BL_BC_* */
	uint8_t stripe;         /* drawn white with a band */
} bl_ballid_t;

/* groups, 8-ball */
enum { BL_GRP_OPEN, BL_GRP_SOLIDS, BL_GRP_STRIPES };

/* 8-ball: which shots are called (WPA 1.7: every shot, unless obvious) */
enum {
	BL_CALL_ALL,            /* WPA: the ball and the pocket, every shot */
	BL_CALL_EIGHT,          /* only the 8's pocket */
	BL_CALL_NONE,           /* none: any ball of the group counts, the 8 anywhere */
	BL_CALL_COUNT
};

/* who breaks the next rack */
enum { BL_BREAK_ALTERNATE, BL_BREAK_WINNER, BL_BREAK_COUNT };

/* the options a match is played with */
typedef struct {
	int calls;              /* BL_CALL_*, 8-ball */
	int three_ball;         /* 9-ball: regulation 16, the three-ball break */
	int break_rule;         /* BL_BREAK_* */
	int race;               /* racks to win the match: 1 is a single rack */
} bl_opts_t;

/* fouls (WPA section 3) */
enum {
	BL_FOUL_NONE,
	BL_FOUL_SCRATCH,        /* 3.1: the cue ball potted or off the table */
	BL_FOUL_NO_HIT,         /* 3.3: the cue ball met no ball */
	BL_FOUL_WRONG_BALL,     /* 3.2: the first ball met was not a legal one */
	BL_FOUL_NO_RAIL,        /* 3.3: nothing potted and no ball to a rail after */
	BL_FOUL_OFF_TABLE,      /* 3.5: an object ball off the table */
	BL_FOUL_KITCHEN,        /* 3.11: from the kitchen at a ball in it */
	BL_FOUL_BREAK,          /* 9-ball 5.3: nothing potted, fewer than four to a rail */
	BL_FOUL_COUNT
};

/* why a rack was lost (8-ball 4.8, 3.13) */
enum {
	BL_LOSE_NONE,
	BL_LOSE_EIGHT_FOUL,     /* the 8 potted on a foul */
	BL_LOSE_EIGHT_EARLY,    /* the 8 potted before the group was cleared */
	BL_LOSE_EIGHT_POCKET,   /* the 8 in a pocket not called */
	BL_LOSE_EIGHT_OFF,      /* the 8 off the table */
	BL_LOSE_THREE_FOULS,    /* 9-ball: three fouls in a row */
};

/* the choices the rules give a player, and their options */
enum {
	BL_CH_NONE,
	BL_CH_ILLEGAL_BREAK,    /* 8-ball 4.3(d): the incoming player */
	BL_CH_EIGHT_BREAK,      /* 4.3(e): the breaker, the 8 down on a legal break */
	BL_CH_EIGHT_FOUL_BREAK, /* 4.3(f): the incoming player, the 8 down on a foul break */
	BL_CH_BREAK_FOUL,       /* 4.3(g), (h): the incoming player */
	BL_CH_PUSH_OUT,         /* 9-ball 5.4: after a push out, the other player */
	BL_CH_THREE_BALL,       /* regulation 16: after a break short of three */
};
enum {
	BL_OPT_ACCEPT,          /* take the table as it is and shoot */
	BL_OPT_REBREAK_ME,      /* re-rack, and the chooser breaks */
	BL_OPT_REBREAK_YOU,     /* re-rack, and the other player breaks (again) */
	BL_OPT_SPOT8,           /* spot the 8 and play on */
	BL_OPT_SPOT8_KITCHEN,   /* spot the 8, cue ball in hand behind the head string */
	BL_OPT_KITCHEN,         /* cue ball in hand behind the head string */
	BL_OPT_SHOOT,           /* the chooser shoots */
	BL_OPT_PASS,            /* the other player shoots */
	BL_OPT_COUNT
};

/* what the rules made of a shot */
typedef struct {
	int foul;               /* BL_FOUL_* */
	int lose;               /* BL_LOSE_*: the shooter lost the rack */
	bool win;               /* the shooter won the rack */
	bool again;             /* the shooter goes on */
	bool legal_pot;         /* a ball was potted that keeps the shooter at the table */
	int grp;                /* a group was taken on this shot (BL_GRP_*) */
	int choice;             /* BL_CH_* to be made */
	int chooser;            /* by this player */
	uint32_t spot;          /* balls to spot (WPA 1.5) */
	bool in_hand;           /* the next shooter has the cue ball in hand */
	bool in_kitchen;        /* ... behind the head string */
} bl_ruling_t;

typedef struct {
	int game, table;        /* BL_GAME_*, BL_TABLE_* */
	int n;                  /* balls */
	bl_ballid_t id[BL_MAX_BALLS];
	int players;            /* 1 or 2 */
	bl_opts_t o;
	uint32_t seed;          /* the next rack's */

	/* the match */
	int score[2];           /* racks won */
	int racks;              /* racks played */
	int breaker;            /* who broke this rack */
	bool match_over;

	/* the rack */
	int turn;               /* whose shot, 0 or 1 */
	int group[2];           /* BL_GRP_* per player (8-ball) */
	int fouls[2];           /* fouls in a row (9-ball, 3.13) */
	bool breaking;          /* the next shot is the break */
	bool in_hand;           /* the next shooter places the cue ball */
	bool in_kitchen;        /* ... behind the head string (or in the D) */
	bool may_push;          /* 9-ball: the next shot may be a push out */
	bool over;              /* the rack is over */
	int winner;             /* when over: 0 or 1 (-1 for practice) */
	int shots, potted;      /* practice: shots taken, balls down */

	/* the shooter's declarations for the next shot */
	bool push;              /* 9-ball: a push out */
	bool safety;            /* 8-ball: a safety (1.7) */
	int call_ball;          /* 8-ball: the ball called, or -1 */
	int call_pocket;        /* ... and its pocket, or -1 */

	/* a choice the rules give (BL_CH_*) */
	int choice, chooser, nopts;
	int opt[3];             /* BL_OPT_* */

	bl_ruling_t last;       /* the last shot's ruling */
	char msg[64];           /* what happened, in a few words */
} bl_game_t;

/* The options WPA play uses: every shot called, the three-ball break,
 * alternate breaks, a single rack. */
void bl_game_default_opts(bl_opts_t *o);

/* A new match of `game` on a table: the first rack racked in `sim`
 * (initialised here), player 1 to break. `o` may be NULL (the
 * defaults). `seed` varies the racks. */
void bl_game_new(bl_game_t *g, bl_sim_t *sim, const bl_table_t *t, int game,
	const bl_opts_t *o, uint32_t seed);

/* The next rack of the match (after `over`): who breaks it by the
 * break rule. Nothing when the match is over. */
void bl_game_next_rack(bl_game_t *g, bl_sim_t *sim);

/* What the rules make of a shot: the game before it, its report, the
 * table after it. Changes nothing. */
void bl_game_judge(const bl_game_t *g, const bl_report_t *r, const bl_sim_t *sim, bl_ruling_t *out);

/* After a shot came to rest: the ruling applied -- balls spotted, the
 * turn, the groups, ball in hand, a choice, the rack and the match --
 * and msg set. The declarations are cleared. */
void bl_game_after(bl_game_t *g, bl_sim_t *sim, const bl_report_t *r);

/* The chooser's answer: option k of opt[] */
void bl_game_choose(bl_game_t *g, bl_sim_t *sim, int k);

/* May the shooter hit ball i first now (3.2)? */
bool bl_game_legal_ball(const bl_game_t *g, const bl_sim_t *sim, int i);

/* 9-ball: the lowest-numbered ball on the table (its index), or -1 */
int bl_game_lowest(const bl_game_t *g, const bl_sim_t *sim);

/* Does the shooter have to call (8-ball, by the options)? Only the
 * 8 (1), every ball (2), or not (0). */
int bl_game_needs_call(const bl_game_t *g, const bl_sim_t *sim);

/* Puts ball i back on the table by WPA 1.5: on the long string, as
 * close to the foot spot as it goes, behind it first. */
void bl_game_spot(bl_sim_t *sim, int i);

/* Where the cue ball goes for ball in hand, until the player moves it */
void bl_game_hand_spot(const bl_game_t *g, const bl_table_t *t, bl_q16 *x, bl_q16 *y);

/* May the cue ball be put at (x, y) now? (On the cloth, touching
 * nothing, and behind the head string or in the D where the game says
 * so.) */
int bl_game_may_place(const bl_game_t *g, const bl_sim_t *sim, bl_q16 x, bl_q16 y);

/* the index of the ball numbered num, or -1 */
int bl_game_ball(const bl_game_t *g, int num);

/* Short names: a game, a group ("solids"), a foul, an option, the
 * call options */
const char *bl_game_name(int game);
const char *bl_group_name(int grp);
const char *bl_foul_name(int foul);
const char *bl_option_name(int opt);
const char *bl_calls_name(int calls);

#endif
