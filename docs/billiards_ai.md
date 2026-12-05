# billiards: the computer player

The opponent in [billiards](billiards_app.md), at levels 1 to 8. It
plays 8-ball and 9-ball with the same physics
([billiards_physics.md](billiards_physics.md)) and rules
([billiards_rules.md](billiards_rules.md)) a person plays with. It cheats
in nothing, except that it can try a shot in its head on a copy of the
table, as a player imagines one.

The code is `bl_ai.c`: pure C, no Zeitlos headers, integer only.
`tests/ai_test.c` runs it on the host, and `tests/rv/rvai.c` on the
board's CPU.

## Playing it

| | |
|---|---|
| **I** | Who plays: you against the computer (the default), two players, computer against computer, or computer against you (it takes seat 1 and breaks first). |
| **L** | The computer's level, 1 to 8. It starts at 3. |
| Space, Enter, a click, the pad's A | On the computer's turn: get on with it. This cuts the thinking short (it takes the best shot found so far), or skips the swing of the cue, or takes a choice it is showing. |
| Launch words | `2p` (two people), `demo` (computer against computer), `level1` .. `level8`. |

On its turn the panel names its seat `CPU3` (or `C1` and `C2` when it
plays both). It shows "the computer is thinking". Then it swings the
cue round to its line in a little under half a second, holds it there
for a moment, and shoots.

Its choices are shown on the panel's option line for three quarters of
a second before it takes them. In computer against computer, each rack
ends, the next one is racked after two and a half seconds, and so on,
match after match.

On the computer's turn the keys that change the game still work: N, G,
T, M, B, O, I, L, V and the loupe. Those that would move the cue are
ignored.

## How it chooses a shot

**1. Lines, by geometry.** For each ball it may hit first and each
pocket it finds the ghost ball, the place the cue ball must be at
contact. A line counts only if:
- the cue ball's path to the ghost is clear;
- the object ball's path to the pocket mouth is clear;
- the cut is under about 80°;
- the ball goes into the pocket, not across its mouth.

At the higher levels it also looks for one-rail banks (the pocket's
image in a rail), and for combinations (the 9 only, then any ball).

**2. How sure each line is.** This is the aim error it can afford, in
thousandths of a degree. The object ball may miss the middle of the
pocket by the mouth's half-width as the ball sees it, less most of a
ball. It turns `d1 / (2R cos cut)` times as far as the aim does. So:

`tol = margin × 2R × cos(cut) / (object ball's way × cue ball's way)`

Banks get half of that, and combinations a third times the second
cut's cosine. The lines are sorted by `tol`, and the easiest few are
played.

**3. Allowing for throw.** Real cut shots throw the object ball off the
ghost-ball line by up to a couple of degrees, and the physics does too.
So before a line is played, it is played on a table with only the cue
ball and its object ball, up to their contact. The object ball's real
departure is compared with the line, and the aim corrected by the same
geometry. This is done three times at most and converges to a few
hundredths of a degree. The same pass covers squirt and swerve. With
two balls on the table it costs little.

**4. Played out.** Each line, at the level's speeds and spins (stun,
firmer, draw, follow, softer), is played on a copy of the table to
rest (`bl_report_shot`). The rules judge it on a copy of the game
(`bl_game_after`).

**5. Valued.** The result is scored:

| Outcome | Value |
|---|---|
| the rack won | +200,000 |
| the rack lost | −200,000 |
| a ball potted and the turn kept | 60,000, plus 30 × how easy the next shot is (levels 4 and up: position play) |
| the turn passed | −30 × how easy the other player's best shot is (safety play); a foul also costs 30,000, and ball in hand is taken as an easy shot |

A pot that went in on the copy is then weighed by the chance of making
it at this level, `erf(tol / σ)` with σ the level's aim error:
`p × value + (1 − p) × (−18,000)`. A shot meant as a safety that pots a
ball by luck gets no credit for it.

**6. Played again with its own error** (levels 5 and up). The best few
candidates are played two or three more times with the level's error
added. A candidate's value becomes the average of its weighed plain run
and its noisy runs, so a shot that only works when played perfectly
loses to one that works most of the time.

**7. Also considered:**
- **Safeties:** full and half-ball hits on the nearest legal balls, soft
  and firmer.
- **Kicks:** off one rail, when no legal ball can be hit straight.
- **The push out (9-ball):** after the break, if nothing is worth
  shooting, it plays soft rolls in eight directions. It keeps the one
  whose leave is equally poor for the other player to take or to hand
  back.

**Ball in hand.** It tries places behind the ghost of each pot, near
and further back, straight and at 18° either side for position. It
keeps the best (1 to 4 by level) and searches from each. Behind the
head string it keeps to the kitchen.

**The break.**
- 8-ball: from the middle of the head string at the apex ball.
- 9-ball: from near the side rail at the 1, as most 9-ball players
  break.
- Hard, with a touch of draw.

**The rules' choices.** These are made from how the table lies, by the
same geometric ease, without physics:

| Choice | It takes |
|---|---|
| Illegal break (8-ball) | play on if there is a shot worth 40%, else re-rack and break |
| The 8 on its own legal break | spot it and play on if there is a 30% shot, else break again |
| The 8 on the other's foul break | spot it, ball in hand behind the line |
| Another foul on the break | whichever is easier: the table as it lies, or ball in hand behind the line |
| After a push out; a break short of three (9-ball) | shoot if there is a shot worth 38% (a little more at the lower levels), else hand it back |

**The call.** 8-ball's call is the line it chose: the ball and the
pocket. For a bank, it is that pocket. For a combination, it is the
second ball. Shots that aren't pots are declared as safeties.

**Its error.** The planned shot is shot with the level's error:
- in the aim, one sigma as in the table below;
- in the speed, the % below;
- in the tip's place, the fraction of R below.

Each is close to normal (the sum of four uniforms). The error is the
only luck. Without it, the same table, level and seed always give the
same decision, whether it thinks all at once or in pieces.

## The levels

| Level | Lines played | Speeds and spins each | Safeties | Banks | Combinations | Position | Played again | Places (ball in hand) | Aim error (σ) | Speed | Tip |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 1 | 1 | -- | -- | -- | -- | -- | 1 | 1.5° | 18% | 0.08 R |
| 2 | 2 | 1 | -- | -- | -- | -- | -- | 1 | 0.9° | 14% | 0.06 R |
| 3 | 2 | 2 | 2 | -- | the 9 | -- | -- | 1 | 0.55° | 11% | 0.045 R |
| 4 | 3 | 3 | 2 | -- | the 9 | yes | -- | 2 | 0.35° | 8% | 0.035 R |
| 5 | 3 | 4 | 3 | yes | the 9 | yes | 2 × 2 | 2 | 0.22° | 6% | 0.025 R |
| 6 | 4 | 5 | 3 | yes | all | yes | 2 × 2 | 3 | 0.14° | 4% | 0.018 R |
| 7 | 4 | 6 | 4 | yes | all | yes | 3 × 2 | 3 | 0.08° | 3% | 0.012 R |
| 8 | 5 | 6 | 4 | yes | all | yes | 3 × 3 | 4 | 0.04° | 2% | 0.008 R |

## How it plays

`make ai` (part of `make test`, 20 racks a pairing) has the levels play
each other, breaks alternating. Over 60 racks a pairing
(`make ai AIRACKS=60`):

| 9-ball | Score | Pots made |
|---|---|---|
| level 8 v 6 | 46–14 | 81% v 62% |
| level 6 v 4 | 44–16 | 64% v 51% |
| level 4 v 2 | 40–20 | 52% v 30% |
| level 8 v 4 | 47–13 | 78% v 47% |
| level 6 v 2 | 47–13 | 68% v 32% |
| level 3 v 1 | 35–25 | 48% v 30% |

| 8-ball | Score | Pots made |
|---|---|---|
| level 8 v 6 | 49–11 | 86% v 72% |
| level 6 v 4 | 53–7 | 66% v 50% |
| level 4 v 2 | 54–6 | 54% v 32% |
| level 8 v 4 | 60–0 | 83% v 55% |
| level 6 v 2 | 58–2 | 67% v 32% |
| level 3 v 1 | 52–8 | 43% v 27% |

Every higher level beats the lower one. 9-ball's results are closer,
because the 9 on the break and a lucky combination can take a rack
from anyone. Fouls run from about 0.2 a rack at level 8 to 3 or 4 at
level 1.

The test also checks that:
- level 8 makes 20 of 20 easy pots, with its error;
- a choice gets an answer;
- ball in hand behind the line goes behind the line;
- a hurried decision is a real shot;
- the same table gives the same move, thought in one piece or in steps
  of 25.

## What thinking costs

The board's CPU, in the simulator (`make rvbench`, `tests/rv/rvai.c`):
cycles for one decision, on a table after the break and on two later
ones.

| Level | Physics runs | zeitlos32p, DDR3 | Lakritz |
|---|---|---|---|
| 1 | 1 | 2–5 M (0.05–0.1 s) | 5–11 M (0.1–0.2 s) |
| 3 | 6 | 8–16 M (0.2–0.35 s) | 18–39 M (0.4–0.8 s) |
| 5 | 15–19 | 28–56 M (0.6–1.2 s) | 62–136 M (1.3–2.8 s) |
| 7 | 28–34 | 51–114 M (1.1–2.4 s) | 113–282 M (2.4–5.9 s) |
| 8 | 31–43 | 64–140 M (1.3–2.9 s) | 142–343 M (3.0–7.1 s) |

(Seconds at 48 MHz. A table full of balls costs most: every physics
step looks at every pair.)

So the thinking is done a little at a time. `bl_play_think()` runs
`BL_AI_STEPS` (48) physics steps once each pass of the app's loop,
which reads its messages every pass, so the window stays live. After
`BL_AI_PATIENCE` (3 seconds) it settles for the best found so far
(`bl_ai_hurry`), so level 8 on Lakritz plays within three seconds,
looking at a little less. The lines are played easiest first, so what
it skips is the least likely to matter.

Thinking needs about 46 KB more bss: the copies of the table it plays
on, and its candidates.

## Not yet

- **Shots it never plays:** two-rail banks, kick banks, caroms off
  another ball, jump shots (there are none), and masse or swerve on
  purpose. It uses only the stun, draw and follow speeds.
- **Safeties are few and simple.** Hiding the cue ball behind a ball is
  found only when one of those few lands there.
- **A strategy for the rack as a whole:** breaking up clusters, choosing
  a group by how runnable it is. It looks one shot ahead (two, counting
  the shot it leaves).
- **Snooker** comes in phase 5.
