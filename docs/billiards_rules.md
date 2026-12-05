# billiards: the rules

How [billiards](billiards_app.md) judges a shot. It plays 8-ball and
9-ball by the World Pool-Billiard Association's **Rules of Play,
effective 2025-09-15**, and every rule number below is theirs. Practice
has no rules beyond "a scratch gives you ball in hand".

The rules engine is pure C with no Zeitlos headers: `bl_report.c`,
`bl_game.c` and `bl_rules.c` in `sw/apps/billiards`. The casebook
(`tests/casebook.c`) runs it on the host.

## The shot report

The rules never look at the physics directly. While a shot runs, a hook
on the physics' events (`bl_report_hook`) writes a **report**. The hook
also looks at the table at every event, and the session looks once a
frame. The report holds:

| Field | What it is | Used by |
|---|---|---|
| `first[]`, `first_x[]` | The balls the cue ball met first. Contacts within 1 ms of each other count as one "first". | 3.2 wrong ball first: a legal ball and an illegal ball hit "at nearly the same instant" count as the legal ball first |
| `rail_after` | Some ball reached a rail after the first contact | 3.3 no rail after contact |
| `railed` | The object balls that reached a rail | 4.3 and 5.3: four balls to a rail on the break |
| `pot_ball[]`, `pot_pocket[]`, `potted` | Each ball pocketed, and which pocket it went in, in order | calls, groups, the 8 and the 9 |
| `off` | The balls that left the table | 3.5 ball off the table |
| `scratch` | The cue ball was pocketed or left the table | 3.1 |
| `crossed` | The object balls whose centre went above the head string, during the shot or at rest | Regulation 16, the three-ball break |
| `cue_crossed` | The cue ball's centre reached the head string before its first contact | 3.11 |
| `on_start`, `on_rail[]` | The balls on the table at the start, and which rails each was touching | 2.7 frozen balls; the lowest ball; "group cleared" |

**Frozen balls (2.7).** A ball touching a rail when the shot starts has
not "reached" that rail until it leaves it (by more than 1 mm) and comes
back. So pushing a frozen ball into its own rail is no rail.

A cue ball meeting a rail and a ball within 1 ms counts as meeting the
ball first (3.3), so that rail counts as after contact.

The rules use only the report and the table as it ends up, so a test
can write a report by hand. Most of the casebook does exactly that.

## Calls and declarations

Before a shot, the shooter may declare:

- **8-ball, the call (1.7).** The ball and the pocket. The call follows
  the aim: the ball is the one the cue ball will meet, and the pocket
  is the one that ball's line runs closest to. A ring on the table
  shows the called pocket.
  - **K** (or **X** on the pad) calls the next pocket. After the last
    pocket comes **safety**, then back to the aim's own call.
  - A click on a pocket calls it.
  - The call is cleared after every shot, and whenever the aim moves
    to another ball.
- **8-ball, safety (2.16).** Press P. Any ball pocketed stays down, and
  play passes.
- **9-ball, push out (5.4).** P, on the shot right after the break,
  when the panel says "may push".

## Choices

Where the rules let a player decide, the game stops and asks that
player. The panel shows the options as `1 ... 2 ... 3`:

- 1, 2 or 3 takes an option;
- Left and Right, then Enter, also take one;
- so does a click on an option, or the pad (left/right, then A).

| When | Who decides | Options |
|---|---|---|
| 8-ball: illegal break (4.3d) | the incoming player | play on (accept the table) · re-rack, I break · re-rack, you break again |
| 8-ball: the 8 on a legal break (4.3e) | the breaker | spot the 8 and play on · re-rack, I break |
| 8-ball: the 8 on a foul break (4.3f) | the incoming player | spot the 8, ball in hand behind the line · re-rack, you break |
| 8-ball: another foul on the break (4.3g, h), cue ball still on the table | the incoming player | play on · ball in hand behind the line |
| 9-ball: after a push out (5.4) | the other player | I shoot · you shoot |
| 9-ball: a break short of three (regulation 16) | the incoming player | I shoot (no push out) · you shoot (the breaker may push out) |

If the cue ball was pocketed on an 8-ball break foul, nothing is asked:
the incoming player has ball in hand behind the line.

## 8-ball (WPA section 4)

**The rack (4.2).** The 8 goes in the middle of the third row. One
solid and one stripe go in the back corners. The rest are random, from
a seed per rack. The apex ball sits on the foot spot.

**The break (4.3).**
- The cue ball is in hand behind the head string. No call, and any
  ball may be hit first.
- **Legal break:** a ball pocketed, or four object balls driven to a
  rail. The table stays **open** after a legal break, even when balls
  went down.
- **Not legal:** the incoming player gets the illegal-break choice.
- **The 8 down:** not a loss. It brings the choices above.
- **Balls off the table** stay off, except the 8, which is spotted.
- **A scratch:** see "Choices".
- **Losing the rack (4.8) does not apply to the break.**

**Open table (4.4).**
- Any ball may be hit first except the 8. The one exception: if a whole
  group is already down, the shooter may claim it and play the 8.
- Legally pocketing the **called** ball takes its group. The other
  player gets the other group.
- If the called ball misses, the table stays open and play passes.
  Other balls that went down stay down.

**Play (4.5, 4.6).**
- The shooter stays at the table while the called ball goes into the
  called pocket.
- The first ball hit must be from the shooter's group, or the 8 once
  the group is cleared.
- A ball pocketed that wasn't called stays down, and play passes. It is
  not a foul.

**Fouls (4.9).** Each standard foul gives the incoming player the cue
ball in hand anywhere:
- the cue ball pocketed or off the table (3.1);
- the wrong ball first (3.2);
- no ball hit, or no rail after contact (3.3);
- an object ball off the table (3.5);
- bad play from behind the head string (3.11): from ball in hand
  behind the line, the first ball met is also behind it, and the cue
  ball never crossed the line first.

Balls pocketed on a foul stay down. Object balls are never spotted;
only the 8 is, on the break (4.7). There is **no three-foul rule** in
8-ball (3.13).

**Losing the rack (4.8).** The shooter loses if, after the break, they:
- pocket the 8 on a foul;
- pocket the 8 before their group is cleared, including on the same
  shot as the group's last ball;
- pocket the 8 in a pocket not called, which includes a safety;
- drive the 8 off the table.

A scratch while playing the 8, when the 8 doesn't go down, is only a
foul.

**Options** (O cycles them, starting a new match):

| | |
|---|---|
| call shots | WPA: the ball and the pocket, every shot (the default) |
| call the 8 | only the 8's pocket. Any ball of your group keeps you at the table; on an open table, the first ball down decides the groups |
| no calls | as "call the 8", and the 8 may go in any pocket |

## 9-ball (WPA section 5)

**The rack (5.2).** A diamond with the 1 at the front and the 9 in the
middle **on the foot spot**. The rest are random.

**The break (5.3).**
- The cue ball is in hand behind the head string, and the 1 must be hit
  first.
- If nothing is pocketed, four object balls must reach a rail, or it is
  a foul.
- **Regulation 16 (the three-ball break),** on by default; O turns it
  off. If nothing else is wrong but fewer than three object balls were
  pocketed or crossed the head string, the break is illegal rather than
  a foul. The incoming player chooses as in "Choices". The 9 is spotted
  if it went down on such a break.
- The 9 pocketed on a legal break wins the rack.

**Push out (5.4).**
- Only the shot right after a foul-free break, declared with P.
- Wrong ball first (3.2) and no rail (3.3) don't apply, but a scratch
  or a ball off the table is still a foul.
- The 9 pocketed on a push out is spotted.
- After a push out with no foul, the other player chooses who shoots.

**Play (5.5).**
- The lowest-numbered ball on the table must be hit first.
- Any ball legally pocketed keeps the shooter at the table.
- The 9 legally pocketed wins, by combination too.

**Fouls (5.7).**
- Ball in hand anywhere.
- A 9 pocketed or driven off on a foul is spotted (5.6). Other balls
  stay down and are never spotted.
- **Three fouls in a row lose the rack (3.13).** The count is per
  player and per rack, and a legal shot (a legal push out too) clears
  it. A player who comes to the table on two fouls is warned on the
  panel ("on two fouls").

## Spotting (1.5)

A spotted ball goes on the long string as close to the foot spot as it
can, behind the spot first, against any ball in the way. If the whole
line behind the spot is taken, it goes in front of the spot instead.

## The match

**M** sets the length: one rack, or a race to 3, 5, 7, 9 or 11. **B**
sets who breaks: the players in turn (the default) or the winner of the
last rack. Changing either starts a new match. The panel shows the
score and the race ("P1 2  P2 1  to 5"). At the end of a rack, Space (a
click on the table, or A) racks the next one. At the end of the match,
N starts another.

## Launch words

`run billiards 9ball race5 winner`: the words can come in any order.

| Word | Means |
|---|---|
| `8ball`, `9ball`, `practice`, `snooker`, `carom` | the game (snooker and carom are practice on those tables) |
| `7ft`, `8ft` | the table size (9 ft without one) |
| `race3` .. `race11` | the match |
| `winner` | the winner breaks |
| `call8`, `nocalls` | 8-ball's calls |
| `nothree` | 9-ball without regulation 16 |
| `bench` | print the physics' cost on the console |

## Not modelled

- **Fouls the physics can't commit.** Touching a ball, double hits,
  push shots, a foot off the floor, jump shots, playing out of turn. A
  cue ball frozen to an object ball may be shot into it (3.7), and that
  ball counts as hit.
- **1.6:** asking for the nearest legal ball to be spotted when every
  legal ball is behind the head string while you have ball in hand
  there. This can only happen after a break foul, and almost never
  does.
- **Unsportsmanlike conduct, time limits, the referee.**
- **The lag.** Player 1 breaks the first rack (the computer, when it
  plays seat 1).
- **Unclear WPA wording.** Where the rules don't say how two fouls
  combine (an illegal 8-ball break that also scratched), the illegal
  break wins. The incoming player then chooses, and if they accept the
  table, they get ball in hand behind the line.

## Testing

`make rules` (part of `make test`) runs `tests/casebook.c` in three
parts.

**1. Rulings.** 64 hand-written cases, each with the ruling the
WPA rules give and the rule number in its name. They cover:
- every case in "Choices";
- each foul, and where the cue ball goes after it;
- each way to lose the rack;
- 3.11 out and back;
- legal and illegal balls hit "at nearly the same instant";
- safety and push outs;
- the call options;
- regulation 16 on and off;
- three fouls, with the warning, and a legal shot clearing the count;
- the match, with each break rule;
- spotting.

**2. Reports of real shots** through the physics:
- a pot into the called corner, with the right pocket and the right
  first ball;
- a soft touch with no rail, which the rules call a foul;
- a rail after contact;
- a frozen ball pushed into its own rail (2.7);
- the cue ball played off its own rail;
- the cue ball out past the head string and back (3.11);
- a straight shot at a ball in the kitchen, which the rules call a
  foul.

**3. Racks.** `RACKS` racks of each game (300 by default) played through
the session by a simple player (not the computer player of
[billiards_ai.md](billiards_ai.md), which has its own tests). It breaks straight at the apex ball and
then takes the easiest cut of a legal ball, with a little error. Now
and then it pushes out, declares a safety, or calls another pocket, and
it takes random options when asked. After every shot the test checks
that:
- the game is never stuck: there is always a ball to place, a shot or
  a choice;
- no two balls overlap;
- the score adds up.

Every rack must end within 400 shots. From 300 racks of each game:

| | 8-ball | 9-ball |
|---|---|---|
| shots a rack | 21 | 14.5 |
| a ball down on the break | 52% | 42% |
| the 8 / the 9 down on the break | 0.7% | 4.3% |
| breaks short of three | -- | 0.7% |
| breaks that scratched | 10% | 12% |

These numbers depend on the simple player as much as on the physics. A
straight break from the middle of the head string scratches 1% of the
time; the player places the cue ball anywhere along the head string,
and its breaks from off-centre scratch more.
