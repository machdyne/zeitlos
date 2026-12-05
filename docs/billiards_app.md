# billiards

Kind: a **dual app** ([app_kinds.md](app_kinds.md)). The desktop face
is a resizable black-and-white window. The screen face is the same
table on a 320x240 screen: in black and white, in 16 colours in the
colour window, in 64 colours full screen on a board with six planes or
more (shaded balls). Every face works without colour; colour is never
needed to tell the balls apart.

    cd sw/apps/billiards && make       # billiards.bin
    make test                          # every host test, about 25 seconds
    make render                        # pictures of every face: tests/out/*.png
    make rvbench                       # the cost on the board's CPU

Pool, snooker and carom tables seen from above, on a physics that does
what real balls do: slide and roll, stun, draw and follow, swerve and
massé, throw, squirt, side off the cushions, rattles in the jaws
([billiards_physics.md](billiards_physics.md)). 8-ball and 9-ball by
the WPA's rules, one rack or a match
([billiards_rules.md](billiards_rules.md)), against the computer at
eight levels ([billiards_ai.md](billiards_ai.md)), against another
player at the same machine, or the computer against itself; practice on
every table.

**Status: phase 4 of the plan (`claude/billiards-proposal.md`)**: the
computer player. Host-tested, measured on the board's CPU, and run in
the system emulator; board test pending. Snooker (phase 5) and the
other games come next.

## Playing

The cue lies behind the cue ball, along the aim. Set the power and
where the tip meets the ball, and shoot. The shot then plays out; a
dotted line, a ring and two short lines show where it should go
(the aim aids).

- **Aim**: the pointer (the aim follows it across the table), the
  arrow keys (Shift fine, Ctrl finer), the wheel (a tenth of a degree a
  notch, Shift a hundredth), or the pad.
- **Power**: Up and Down, Home for full and End for the least, or the
  pointer: press on the table, draw the cue back, let go. How far back
  is how hard.
- **The tip** (spin): W A S D move where it meets the ball, X puts it
  back in the middle, or click the ball in the panel. Past 0.55 of the
  radius from the middle is a miscue: the marker turns red, and the tip
  slips off the ball.
- **The cue's elevation**: Q and E, in 5 degree steps up to 70. Raised
  with side, the ball swerves; raised high, massé.
- **Shoot**: Space or Enter. During a shot, Space (or a click) shows
  its end at once.

The panel under the table shows, on its first line, whose turn it is
(`>`), the groups (8-ball) or the ball on (9-ball), and in a match the
score and the race; on the second, what just happened; on the third,
the call or what may be declared -- or the options of a choice the
rules give, numbered. Beside them: the power, the elevation, and the
cue ball with the tip's place on it.

**8-ball's call** follows the aim: the ball the cue ball will meet, and
the pocket its line runs closest to, ringed on the table. K (a click on
a pocket, X on the pad) calls another; after the last pocket, a
safety. **9-ball's push out**: P, on the shot after the break. When the
rules give a player a choice -- the 8 on the break, after a push out --
the panel lists the options; 1, 2, 3 (or a click) take one. All of it:
[billiards_rules.md](billiards_rules.md).

### Keys

| Key | Does |
|---|---|
| Left, Right | aim (Shift: fine, Ctrl: finer) |
| Up, Down | power (Shift: finely); Home full, End the least |
| Space, Enter | shoot; during a shot, to its end; with ball in hand, put the ball down; on the computer's turn, hurry it |
| W A S D, X | the tip on the ball; X the middle |
| Q, E | the cue lower, higher |
| Tab, Z | the loupe on or off |
| V | the aim aids: full, normal, pro |
| R | replay the last shot |
| U, Backspace | undo the last shot (practice) |
| K | 8-ball: call the next pocket; after the last, a safety; then the aim's own again |
| P | 9-ball: a push out (after the break); 8-ball: a safety |
| 1, 2, 3 | take an option of a choice (also Left/Right and Enter) |
| N | a new match |
| G | the game: 8-ball, 9-ball, practice |
| I | who plays: you v the computer, two players, computer v computer, computer v you |
| L | the computer's level, 1 to 8 |
| M | the match: one rack, a race to 3, 5, 7, 9, 11 (a new match) |
| B | who breaks: in turn, or the winner (a new match) |
| O | 8-ball: call shots, call the 8, no calls; 9-ball: the three-ball break on or off (a new match) |
| T | the table: 9 ft, 8 ft, 7 ft pool, 12 ft snooker, carom |
| F1 | help |
| F10, the colour icon | the screen face in the window, and back |
| F11 | full screen (from either face); Esc there comes back |
| C | full screen: colour or black and white (the runtime's) |

### Mouse

| | Does |
|---|---|
| moving over the table | aims at the pointer |
| press, draw back, let go | shoots, as hard as it was drawn |
| a click on the ball in the panel, or a drag on it | sets the tip |
| a click or drag on the power bar | sets the power |
| a click on a pocket | calls it (8-ball) |
| a click on an option | takes it |
| a click on the table, a rack over | the next rack |
| a click, the computer's turn | hurry it |
| the right button, held | the loupe at the pointer |
| the wheel | aims finely |

### Gamepad (screen face)

Left/Right aim -- slowly at first, faster the longer they are held,
very finely with X held. Up/Down power. A shoots (and puts a ball in
hand down). B held with the d-pad moves the tip. X tapped on its own
calls the next pocket (8-ball) or declares a push out (9-ball). Y the
loupe. Start a new match, Select a replay. With a choice to make, the
d-pad picks and A takes; with a rack over, A racks the next; on the
computer's turn, A hurries it.

## The aim aids (V)

| | Shows |
|---|---|
| full | the line to the first ball or cushion, the ghost ball (where the cue ball will be at contact), the object ball's line to the cushion, and the cue ball's tangent line (where a stun shot goes: the 90 degree rule) |
| normal | the line, the ghost ball, and the start of the object ball's line |
| pro | the line to the first contact only |

They are straight lines, as a player sees the shot. The real shot
differs by throw, squirt, swerve and spin -- which is the game.

## The loupe

On the 320x240 screen a pool ball is 7 pixels across and a snooker ball
4. The **loupe** shows a corner of it three times the size (twice on
the desktop): where the cue ball will meet the object ball while
aiming, the cue ball while it is in hand. It follows the aim, so it
never needs moving: it sits where it hides least -- never on what it
shows or on the cue ball, then on as few balls as it can, at a corner or
the middle of the top or bottom cushion. Held, the right button puts it
on the pointer instead, anywhere on the table. Tab or Z (Y on the pad)
turns it off and on. It is on at first on the screen face and off on
the desktop face, whose balls are 12 pixels across with their numbers.

## Games

**The computer** plays player 2 at first, at level 3: I changes who
plays, L its level ([billiards_ai.md](billiards_ai.md)). On its turn the
panel names it (`CPU3`), says it is thinking, and then its cue swings
round to its line and it shoots; Space hurries it.

**8-ball** and **9-ball**, two players at one machine, by the WPA's
Rules of Play (2025-09-15): every shot judged from what it did -- the
first ball hit, the rails, the pockets -- with ball in hand after a
foul, the calls, push outs, the three-ball break, three fouls in a row
in 9-ball, and the choices the rules give. Player 1 breaks first, with
ball in hand behind the head string. One rack, or a match of several
(M), the breaks in turn or to the winner (B). The rules, the choices
and what is not modelled: [billiards_rules.md](billiards_rules.md).

**Practice**, on any table: the rack the table has (an 8-ball rack on
pool tables, the reds and colours on snooker, the three balls on
carom), shots and balls down counted, undo and replay. The cue ball
potted comes back in hand.

`run billiards 9ball race5` starts there: words for the game (`8ball`,
`9ball`, `practice`, `snooker`, `carom`), the table (`7ft`, `8ft`), the
match (`race3` .. `race11`, `winner`) and the rules' options (`call8`,
`nocalls`, `nothree`) and the players (`2p`, `demo`, `level1` ..
`level8`), in any order; `run billiards bench` prints what
the physics costs on this board on the console.

## Replay and undo

**R** plays the last shot again, from the table as it was: the physics
is the same every time, so the replay is the shot. The table after it is
the table before it. **U** (practice) puts the table back as it was
before the last shot.

## Sound

The tip, balls meeting (three loudnesses, by how hard), the cushions,
a ball dropping, a miscue -- panned to where on the table it happened,
on the hardware mixer ([sfx.md](sfx.md)). No music. The desktop face
has sound too: the app takes the mixer itself until the runtime first
has the window, which keeps it afterwards.

## How it is built

| File | What |
|---|---|
| `bl_fix`, `bl_table`, `bl_phys`, `bl_rack` | the physics and the tables ([billiards_physics.md](billiards_physics.md)) |
| `bl_report` | the shot report: what a shot did, from the physics' events, for the rules |
| `bl_game`, `bl_rules` | the balls a game uses, the racks, the match, and the rules of 8-ball and 9-ball ([billiards_rules.md](billiards_rules.md)) |
| `bl_aim` | the aim aids' straight lines |
| `bl_ai` | the computer player: lines by geometry, the aim corrected for throw, each line played out and valued, its error by level ([billiards_ai.md](billiards_ai.md)) |
| `bl_play` | the session: the cue, the shot computed ahead, replay, undo, ball in hand, the call and declarations, the rules' choices, the computer's turn, the keys and the pad |
| `bl_canvas` | a picture composed in memory (mahjong's canvas, with discs and lines) |
| `bl_view` | the picture on a canvas of any size, the loupe, the panel, the pointer, and what changed |
| `bl_face` | the canvas on the screen face: its paint() for the arcade runtime |
| `bl_sound` | the sounds |
| `billiards.c` | the window, the two faces, speech |

Everything but the last three includes nothing of Zeitlos but the
font's struct, so the host tests run the shipped code.

**A shot is computed ahead.** Everything a shot will do is decided when
the tip meets the ball. So when you shoot, the physics runs the first
half second at once -- the break's contact with the rack, its heaviest
moment, is in it -- while the cue's stroke is drawn (8 frames), and
then keeps three frames a frame ahead of what is shown, in a ring of 64.
A frame of physics that takes longer than a frame of the screen is
never seen as a stall.

**One canvas, two faces** (as mahjong). The table is composed in
memory and copied to the screen only where something changed: on the
desktop face by `z_fb_hw_blit_mem()` into the window's visible pieces,
on the screen face by the runtime's paint() (`ar_plane()` a plane at a
time, `ar_bitmap_opaque()` in black and white). Every frame the view
lists what can change -- each ball, each piece of the aim lines and the
cue, the loupe, the panel -- with the rectangle it covers and what is in
it; where that differs from last frame's, the rectangles are composed
again from nothing and copied. A moving ball's old and new places are
one rectangle when they overlap. Composing a rectangle draws exactly
what composing the whole canvas draws there.

**The colours** are roles (`BL_C_*`): the cloth, the rubber, the wood,
the eight ball colours, the text, the aim, the panel, the cue. In 64
colours each ball colour has a shadow and a highlight. In black and
white each role is an 8x8 pattern: the cloth white with a faint weave,
the rails dark, the solids, the snooker colours and the reds told apart
by their patterns and the stripes by their white band, every ball
outlined in black. A colour window of only eight colours (a six-plane
board) gets the black-and-white picture, which the balls need fewer
than sixteen colours to be told apart in.

## Testing

`make test`:

- the physics ([billiards_physics.md](billiards_physics.md), "How it
  is tested"): 156 checks and 20,000 random shots;
- `tests/ai_test.c` (`make ai`): the computer -- the levels against
  each other in both games, 20 racks a pairing, each level beating
  those below; easy pots made; choices answered; ball in hand placed
  where it may go; a hurried decision; the same table giving the same
  move ([billiards_ai.md](billiards_ai.md), "How it plays");
- `tests/casebook.c` (`make rules`): the rules -- 64 rulings for
  hand-made shot reports, the reports of real shots, and 300 racks of
  each game played through the session
  ([billiards_rules.md](billiards_rules.md), "Testing");
- `tests/render.c`: scripted sessions -- the break placed and taken,
  shots with spin, replay, undo on every table, the loupe -- on the
  desktop face at two sizes and the screen face in black and white, 16
  and 64 colours; and the rules on the panel and the table -- 9-ball's
  push out and its choice taken by a click, 8-ball's ringed pocket, K
  and safety, the 8 on the break's choice, a rack's end and the next;
  and the computer playing itself, 9-ball and 8-ball, its thinking a
  step a pass as the app's loop does it. After every one of 35,842
  frames the canvas the app keeps is
  compared, pixel for pixel, with one composed from nothing. And the
  ball in hand staying put when a face reports the pointer
  without its moving (entering full screen reports 0,0: the ball once
  went there, into the corner pocket, and the break was a scratch);
- `tests/screen.c`: the screen face through the arcade runtime's host
  build -- the window, the colour window, full screen in colour and in
  black and white, covered by another window -- with the pointer placing
  the ball in hand, aiming and drawing the cue back, and every frame
  checked by the runtime against a full repaint;
- `includecheck` (the headers resolve as the target build has them) and
  `nofloat` (no floating point in what runs on the board).

`make render` turns the pictures into PNGs (tests/out/*.png and a
contact sheet). `make rvbench`, on the board's CPU in the simulator:

| A frame, mean, cycles | Lakritz (picorv32) | zeitlos32p, DDR3 |
|---|---|---|
| the physics, computing ahead, and the shot report | 40,000 (0.8 ms) | 17,500 (0.4 ms) |
| composing what changed: screen face, 16 colours | 148,000 (3.1 ms) | 68,000 (1.4 ms) |
| ... black and white | 129,000 (2.7 ms) | 57,000 (1.2 ms) |
| ... the desktop face, 600x380 | 229,000 (4.8 ms) | 100,000 (2.1 ms) |

(ms at 48 MHz, over a break and four shots after it; the copy to the
screen is the blitter's and not counted.) The heaviest frames -- 4 to
5 million cycles on Lakritz -- are a shot's first and last: the aim
lines, the loupe and the panel drawn again. And the computer's
thinking: from 0.1 s (level 1) to 3--7 s (level 8) a decision on Lakritz,
half that on zeitlos32p -- done a little a pass of the loop, and cut
short after three seconds ([billiards_ai.md](billiards_ai.md), "What
thinking costs").

### In the system emulator

[zsys](zsys.md) runs the whole system -- BIOS, kernel, wm -- with the
app on a card, and takes a screenshot when it stops (`--seconds`, the
machine's time). The session that found the pointer bug above:

```
make BOARD=lakritz os bios apps                  # (PREFIX, RISCV_PREFIX)
cd sim/sys && make zsys
python3 mksimimg.py --bios ../../sw/bios/bios.bin \
    --kernel ../../sw/os/kernel.bin --zar ../../output/lakritz/apps.zar \
    -o out/boot.img
mkfs.fat -C out/bl.img 16384 && mmd -i out/bl.img ::/apps
mcopy -i out/bl.img ../../sw/apps/billiards/billiards.bin ::/apps/billiards
./zsys --flash out/boot.img --sd out/bl.img --snapshot --fast \
    --seconds 11 --after "init: done" --type "run /apps/billiards\n" \
    --wait 7000 --keys '\{F11}' --wait 1000 --keys '\n' --wait 600 \
    --keys ' ' --screenshot out/break.png
```

That is full screen, the ball put down, the break, and the picture
about a second into it; leave out `\{F11}` for the desktop face, or use
`\{F10}` for the screen face in its window. Launch words go on the
command: `--type "run /apps/billiards 9ball race3\n"`. Checked so far:
the desktop face in black and white and in colour, full screen in 64
colours, a break played to the end ("Player 1 again", the aim lines and
the loupe on the next ball); 8-ball's call ringed on the desktop face;
9-ball in a race to 3, the 9 on the break taking the rack; `9ball demo
level5` -- the computer against itself, rack after rack.

`billiards.bin` is 252 KB, with 187 KB of bss: the computer's copies
of the table and its candidates (46 KB), the canvas (57.6 KB,
the screen face's 64 colours), the session (39 KB: the table three
times -- now, the shot being shown, before the last shot -- and the
ring of frames), the view (6.7 KB). Mahjong is 218 KB and 145 KB.

## On the board

### Phase 4 checklist (the computer)

- The window opens with the computer as player 2 (`CPU3` on the
  panel). Break; on its turn "the computer is thinking", then its cue
  swings round, holds, shoots. Space (a click, A) hurries each step.
- I: two players, computer v computer (it plays on by itself, rack after
  rack), computer v you (it breaks). L: its level -- try 1 (misses
  often), 5, 8.
- How long it thinks on this board, level by level: on Lakritz level 8
  should stop thinking at three seconds; on zeitlos32p levels 1--5 within
  about a second. Is the window live meanwhile (drag it, cover it)?
- 8-ball: its call ringed when it aims; its safeties; ball in hand after
  your foul (where it puts the ball); the choices it makes (the 8 on
  its break).
- 9-ball: its push outs, and what it does with yours; three fouls.
- How it plays at each level against you: too strong, too weak, or
  about right -- and what it does that a player would not.

### Phase 3 checklist (the rules)

- 8-ball (the window opens on it): the break from behind the line; with
  a ball down, the same player again and the table still open. Aiming
  after it: a ring on the pocket the object ball's line runs to, and
  the panel's "Call: the N, ringed"; K moves the ring round the
  pockets, then "Safety", then back; a click on a pocket calls it.
- A ball in the called pocket takes its group ("Player 1: solids, and
  again"); in another pocket, the turn passes, no foul. The 8 first on
  an open table, the other group first, nothing hit, no rail: "Foul
  (...): player N, ball in hand", the ball placed anywhere.
- The 8: in the called pocket with the group cleared wins; early, in
  another pocket or with the cue ball loses ("Player 2 takes the rack:
  the 8 too soon"). Space: the next rack (M first for a match).
- G to 9-ball: the diamond with the 9 on the foot spot; "on the 1" on
  the panel; the 1 must be hit first; after the break "(may push)": P,
  a soft shot anywhere, and the other player is asked "1 I shoot  2 You
  shoot" -- by key, by click, by the pad.
- Three fouls in a row lose a 9-ball rack, with "on two fouls" on the
  panel before the third.
- A break short of three (9-ball): the choice; with O, regulation 16 off.
- M: a race to 3; the score on the panel; breaks alternate (B: the
  winner breaks); at the end "Player N wins the match 3-1".
- `run billiards 9ball race5` from the shell starts there.

### Phase 2 checklist (the app)

- The dock's Games group has billiards (an 8-ball with a cue); `run
  billiards` too. The window opens with player 1 to break and the ball
  in hand behind the head string.
- Mouse: the ball in hand follows the pointer, a click puts it down; the
  aim follows the pointer; press, draw back, let go: the break. The
  rack opens, balls drop with a sound each, the panel says what
  happened.
- Keys: aim with the arrows (Shift, Ctrl), power with Up/Down, spin with
  W A S D (the marker moves on the panel's ball), Q/E elevation; Space
  shoots; a draw shot comes back, follow goes on, side changes the angle
  off a cushion; raised cue with side swerves.
- F10: the screen face in colour in the window; the loupe in a corner,
  following the aim, never over the cue ball; right button held: the
  loupe at the pointer. F11: full screen in 16 (or 64) colours; C black
  and white; Esc back; F10 back to the desktop face at the size it had.
- R replays a shot exactly; in practice (G) U undoes it; T changes the
  table: snooker (reds behind the pink, the D, ball in hand in the D),
  carom.
- Sound on both faces; speech (Super+S) says turns and fouls.
- Smoothness at 48 MHz: a hard break plays without a stall on
  zeitlos32p; on Lakritz, frame rate during the break. `run billiards
  bench` prints the physics' cost on this board.
- The feel to tune: how far a lag rolls, how lively the cushions are, how
  much the break pots, how big the pockets play.
