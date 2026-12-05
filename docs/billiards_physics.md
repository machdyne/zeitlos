# billiards: the physics

`sw/apps/billiards/bl_*.[ch]`: balls on cloth, struck by a cue, meeting
each other, the cushions and the pockets. One physics and one table
model under every game the app will have -- 8-ball, 9-ball, snooker,
three-cushion and the rest -- each of which is only rules on top.

**Status: done (phase 1 of `claude/billiards-proposal.md`)**, and under
the app since phase 2 ([billiards_app.md](billiards_app.md)) and the
rules since phase 3 ([billiards_rules.md](billiards_rules.md)). Tested on
the build machine and, for its cost and its numbers, on the board's CPU
in the simulator.

    cd sw/apps/billiards
    make test          # the physics against known results, 30,000 random shots (and the app's tests)
    make fuzz          # 300,000 random shots (N=... for more or fewer)
    make trace         # shots drawn from above: tests/out/*.svg
    make rvbench       # the cost on the board's CPU; board and host agree

| File | What |
|---|---|
| `bl_fix.[ch]` | the fixed-point arithmetic: units, square roots, CORDIC sine and arctangent |
| `bl_table.[ch]` | the tables: sizes, balls, cloth, cushions and pockets, as data |
| `bl_phys.[ch]` | the physics |
| `bl_rack.[ch]` | the shapes of the racks and snooker's spots |
| `tests/phys_test.c` | the tests |
| `tests/bltrace.c` | shots drawn as SVG |
| `tests/rv/` | the board benchmark: rv32im build, run on `sim/cpu.c` |

Nothing in `bl_*.c` includes anything but `<stdint.h>`: no Zeitlos
header, no I/O, no floating point. The tests link the shipped sources.

## Numbers

There is no FPU (rv32im, [muldiv.md](muldiv.md)), so it is integers
throughout. That is also what makes the tests worth having: the board
and the build machine compute the same numbers, bit for bit, so a shot
`make test` runs is the shot the board plays (`make rvbench` checks it).

| Quantity | Representation | One unit |
|---|---|---|
| length | Q16 mm, int32 | 15 nm |
| velocity, and spin as the surface speed R&omega; | Q16 mm/s | 0.000015 mm/s |
| acceleration | Q16 mm/s&sup2; | |
| time | `bl_time`, 2^-24 s, int32 | 60 ns; 128 s in all |
| ratio (friction, restitution) | Q16 | 1/65536 |
| unit vector, sine and cosine | Q30 | |
| angle | `bl_angle`, uint32, 2^32 a turn | 0.0000000838 degrees |

A 12 ft table is 2.3 &times; 10^8 units long and no ball goes faster
than 12 m/s (7.9 &times; 10^8), so lengths and velocities fit int32 and
every product of two fits int64. Masses cancel everywhere -- every ball
on a table weighs the same -- so impulses are written per unit mass.

Square roots are most of what the physics computes: `bl_isqrt64()`
shifts its argument into 32 bits, takes the root there, and one Newton
step and a correction make it exact. `bl_norm3()` is a cheaper root of
three components to about four significant figures, for the friction
at a contact, where that is plenty.

## Tables

A table is data (`bl_table_build()`): a snooker table and a 9 ft pool
table differ only in these numbers.

| | 9 / 8 / 7 ft pool | 12 ft snooker | carom |
|---|---|---|---|
| playing area, mm | 2540 x 1270 / 2235 x 1118 / 1981 x 991 | 3569 x 1778 | 2840 x 1420 |
| ball | 57.15 mm, 170 g | 52.5 mm, 142 g | 61.5 mm, 210 g |
| corner pocket: mouth, jaw angle, point radius, shelf | 116 mm, 142&deg;, 3 mm, 35 mm (7 ft: 121 mm, 30 mm) | 88 mm, 135&deg;, 18 mm, 10 mm | none |
| side pocket | 128.5 mm, 104&deg;, 3 mm, 6 mm (7 ft: 133 mm) | 108 mm, 100&deg;, 20 mm, 5 mm | |
| sliding friction &mu;s | 0.20 | 0.20 | 0.20 |
| rolling resistance &mu;r | 0.010 | 0.0125 (nap) | 0.008 (heated) |
| ball-ball restitution | 0.95 | 0.95 | 0.95 |
| cushion restitution, friction | 0.85, 0.20 | 0.80, 0.20 | 0.88, 0.20 |
| cushion nose height | 63.5% of the diameter | 63.5% | 63% |
| cue mass, tip end mass | 540 g, 10 g | 500 g, 7 g | 500 g, 12 g |
| fastest off the tip | 12 m/s | 10 m/s | 10 m/s |

The pocket dimensions are the WPA's and the WPBSA template's. For the
picture, each pocket also keeps its two points and its facings'
directions (`jx`, `jy`, `fx`, `fy`, `flen`). Pockets
are described as the rule books describe them -- mouth between the
points, the jaw's angle measured through the cushion, the shelf to
where the slate ends -- and built from that: the noses and the angled
facings as straight segments, each point rounded to a circle tangent
to both, and a **fall circle** behind the mouth. A ball whose centre
enters the fall circle has gone down. Rattles in the jaws are not a
special case: they are collisions with the facings and the points.

Coordinates: Q16 mm from the bottom-left corner of the noses, x along
the table. Rails 0-3 are bottom, right, top, left; pockets 0-5 run
counter-clockwise from the bottom-left. The head string is at a
quarter of the length, the foot spot at three quarters; snooker's
baulk line is 737 mm from the bottom cushion and the D 292 mm across.

## A ball on the cloth

A ball's velocity is v, its spin &omega;, and the physics keeps
u = R&omega;, the spin as the speed of the ball's surface: then spin
and velocity have the same units and the factors of the solid sphere
(I = 2/5 mR&sup2;) are plain ratios. The point touching the cloth moves
at

    v + omega x (-R z) = (vx - uy, vy + ux)

which is the **slip**. A ball is in one of four states, and in each
the accelerations are constant, so its path is exact:

| State | When | Motion |
|---|---|---|
| SLIDE | the slip is not zero | friction &mu;s g against the slip, whose direction stays fixed: dv/dt = -&mu;s g &#349;, du/dt = 5/2 &mu;s g (-&#349;y, &#349;x). The path is a parabola -- swerve, mass&eacute;, a draw shot coming back. The slip shrinks at 7/2 &mu;s g, so the ball rolls after \|s\| / (7/2 &mu;s g) |
| ROLL | rolling without slipping | slowed by &mu;r g along its path; stops after \|v\| / &mu;r g |
| SPIN | still, spinning about the vertical | |
| REST | | |

and, in every state, spin about the vertical decays by itself (10.9
rad/s&sup2; on pool cloth). At the end of a slide the last trace of
slip is taken away as friction would take it -- 2/7 from the velocity,
5/7 from the spin -- so the energy can only fall. A centre-ball hit
rolls at 5/7 of its speed; one 2/5 R above the centre rolls at once.

## The cue

The tip meets the ball at (a, -c, b)R in the cue's frame (right,
forward, up), a the side, b the height, c = &radic;(1 - a&sup2; -
b&sup2;), along a cue raised by &theta; (Leckie and Greenspan). For a
cue of mass M and a ball of mass m the impulse is

    F = 2 m V / (1 + m/M + 5/2 (a^2 + b^2 cos^2 + c^2 sin^2 - 2 b c cos sin))

The ball leaves at F cos &theta; and its spin is r &times; F / I, as a
surface speed u = 5/2 F (c sin&theta; - b cos&theta;, a sin&theta;, a
cos&theta;). Raising the cue with side gives the ball spin about a
tilted axis, which curves its slide: swerve, and at steep angles,
mass&eacute;.

**Squirt**: the tip's own mass pushes the ball off the line of the cue,
away from the side struck (Alciatore):

    tan(squirt) = 5/2 a sqrt(1 - a^2) / (1 + m/me + 5/2 (1 - a^2))

about 3&deg; at half a tip (a = 0.5) with a 10 g tip end. Further than
0.55 R from the centre the tip slips: a **miscue**, a weak push with no
spin, reported as such.

## Two balls

The normal impulse is restitution's (0.95). The tangential one is
friction at the contact point, from its full three-dimensional slip --
the cut, and both balls' side, top and back spin -- with Alciatore's
measured coefficient, which falls with the slip speed:

    mu = 0.00995 + 0.108 exp(-1.088 v)        (v in m/s)

and never more than what stops the slip, which for two equal spheres is
\|slip\| / 7. That one law gives **throw** -- cut-induced (the object
ball dragged towards the cue ball's direction, most at slow speed) and
spin-induced (side throws the object ball the other way) -- and the
spin one ball passes to another.

## Three or more balls at once

Balls compress each other: at break speed by about 0.7 mm, over some
270 &micro;s. In a rack the gaps are far smaller than that, so every
contact overlaps every other in time and the impulse spreads through
the whole rack. Taken one pair at a time it runs down the two edge
lines as in a Newton's cradle: nearly all the energy reaches the two
back corner balls, the rack stays shut, and almost nothing is potted.

So when two balls meet with a third within the compression their speed
will cause (0.05 mm, plus 0.1 mm per m/s), the group is solved
together, as elastic spheres: Hertz's force k&delta;^1.5 (k from the
balls' size, mass and phenolic resin), Hunt and Crossley's damping for
the restitution, and the same friction as above, stepped every 3.8
&micro;s (some 70 steps through a contact at break speed) until no two
of them are pressed together or closing within reach. Only the
velocities and spins are kept; the balls are put back where they
started, so nothing can be pushed into a ball outside the group, and
the group's millisecond counts as an instant. The compression is found
without a square root: &delta; = (D&sup2; - d&sup2;) / (D + d), solved
for d = D - &delta; in one step.

With it, a hard break (11 m/s) pots 0.7 balls on average and something
on half of all breaks, and the balls spread across the table.

## Cushions

The nose of the cushion is above the ball's centre (63.5% of the
diameter on a pool table: 15.7&deg; above), so a cushion's impulse has
a vertical part. That is why a ball's rebound depends on its spin --
topspin and backspin change the angle, running side widens it and
check side narrows it -- and why a rolling ball leaves a cushion
sliding and curving. The model is Han's (2005), solved in closed form
for the two cases, the contact sticking and the contact sliding; the
same model serves the facings and the rounded points, with the normal
from the point's centre.

**Pressed, not bounced.** Slower than 10 mm/s into a cushion, the ball
is pressed against it rather than thrown off: a ball that barely
reaches it, or a sliding ball whose spin curls it back into the rail.
Left to bounce, the second would do so ever faster for as long as it
slides. Instead it loses its speed into the cushion and the cushion's
friction takes away the part of its spin that drives it in, so the
ball runs along the cushion. (A real bounce at 10 mm/s comes back a
fraction of a millimetre.) The contact is reported once per stay.

**At rest.** A ball slower than 1 mm/s that touches a ball or a cushion
has stopped -- wedged in the jaws, or between two balls. Without this a
pair of balls jammed in a corner pocket's jaws chattered against each
other and the facings for 390 million steps (one shot in 130,000;
`test_jam()` keeps it).

Both of these only ever take energy away.

## How time moves

`bl_advance(sim, dt)` moves the table on by dt, from event to event:

- the next **change of state** of any ball (a slide becoming a roll,
  a roll stopping, a spin dying), known exactly from each ball's state;
- the next **contact**. For two balls, a ball and a rounded point, and
  a ball and a fall circle: with n the unit vector between the centres
  now, the gap is at least its projection on n, which is exactly a
  quadratic in time, `g + r t + a t^2 / 2`. Nothing touches before
  that quadratic's first root, so the table is moved there and the
  question asked again; the gap shrinks quadratically and in two or
  three such steps is under a micrometre. For a straight cushion the
  distance to the line *is* that quadratic, so one step lands on it.
- the end of dt.

Closer than 1 &micro;m and closing is a contact, resolved where the
balls are. After any contact the two part at 0.05 mm/s at least, so
rounding cannot make them meet again. A cheap box test against how far
each ball can go in the step (its speed and acceleration, by the L1
norm) leaves most pairs before any square root; cushions are looked at
only for a ball near the edge or a corner. Balls at rest cost nothing;
a table at rest costs nothing at all.

The roots are taken in the form 2g / (&radic;(r&sup2; - 2ag) - r),
which has no cancellation and serves both signs of a. When two things
are touching but not closing, the next contact is when the gap is back
where it is -- -2r/a -- measured from the gap as it is, not from the
1 &micro;m threshold, so a ball pressed by its spin does not creep a
little further in at each touch.

A safety stop ends any `bl_advance()` that takes 400,000 steps,
stopping every ball and setting `sim->stuck`. The tests check that it
never fires.

## The shot report

`bl_strike()` and `bl_advance()` record the shot in `sim->ev[]` (512
events; any further ones are counted in `ev_lost`):

| Event | a | b | speed |
|---|---|---|---|
| `BL_EV_STRIKE` | the cue ball | | off the tip |
| `BL_EV_MISCUE` | the cue ball | | |
| `BL_EV_BALL` | ball | ball | closing along the centres |
| `BL_EV_CUSHION` | ball | rail | into the cushion |
| `BL_EV_POCKET` | ball | pocket | |
| `BL_EV_STOP` | ball | | |
| `BL_EV_LOST` | ball | | never, unless something is wrong |

with the time of each. A group solved together reports its contacts in
the order they began. The rules modules read only this and where the
balls came to rest -- first contact, rails after contact, what went
down where -- and never the physics; sounds will come from the same
events. `sim->hook` is called after every event (the tests use it, and
the rules' shot report is built from it: [billiards_rules.md](billiards_rules.md)).

## How it is tested

`make test` (`tests/phys_test.c`, 156 checks), against the textbook
results every player knows and the measurements in the sources below:

| Check | Result |
|---|---|
| centre ball: rolls at 5/7 of its speed, after 2v / 7&mu;g | exact to 0.1% |
| distance to rest: the slide's plus the roll's | within 1 mm |
| struck 2/5 R high: rolls at once | yes |
| stun, full ball: the cue ball keeps (1 - e)/2 | within 1% |
| stun cut, half ball: the balls part at 90&deg; (less, as e < 1) | 85.6&deg; |
| rolling cut, half ball: the 30&deg; rule | 33.7&deg; |
| draw comes back, follow goes on | yes |
| cut-induced throw, half-ball stun | 4.7&deg; slow, 1.3&deg; fast (Alciatore: up to about 5&deg;) |
| spin-induced throw, full ball, half a tip | 2.9&deg;, each side the right way |
| squirt, half a tip | 3.1&deg; away from the side |
| cushion, straight in: straight out, slower | ratio 0.60 |
| cushion at 30&deg;: plain, running side, check side | 26.6&deg;, 40.0&deg;, 23.3&deg; out |
| straight into a corner or a side pocket; along the rail into a corner | in |
| at the side pocket's point | bounces off |
| a fan of 25 shots at a corner from 1 m, &plusmn;7&deg; | 7 go in, the rest rattle out |
| the same break twice | the same table, bit for bit |
| 40 hard breaks | 0.7 balls down on average |
| fixed point: isqrt64 on 200,000 values, CORDIC against libm, exp | exact; 2e-8; 0.008 |

and over **random shots** -- balls placed anywhere, any speed, side,
height and elevation (one in eight up to 70&deg;) -- after every event
and every frame: twice the kinetic energy, translation and rotation,
measured exactly, never rises; no two balls overlap by more than 0.05
mm; no ball is outside the cushions (except in a pocket's mouth);
nothing leaves the table; the safety stop never fires; every shot comes
to rest within 90 s and in fewer than 60,000 steps. `make test` runs
20,000 pool shots with 16 balls, 5,000 snooker shots with 22 and 5,000
carom shots with 3; `make fuzz` ten times as many. Both are clean.

`make trace` draws the shots (break, stun, draw, follow, the two cut
rules, swerve, mass&eacute;, side off a cushion, a long kick, the
corner pocket fan, a snooker break-off, a carom shot): the cushion as
the physics sees it, every path, every ball at rest.

## What it costs on the board

`make rvbench` builds `tests/rv/rvbench.c` and the physics for rv32im
with no library, runs it on the simulator's RV32IM interpreter
(`sim/cpu.c`) under its cycle model (`sim/cost.c`, [sim
README](../sim/README.md)), and builds the same source for the host:
both must print the same hashes of the table after every shot. They
do. Cycles, and milliseconds at 48 MHz:

| | zeitlos32p, DDR3 | zeitlos32p, SDRAM | picorv32, Lakritz | Lakritz + D-cache |
|---|---|---|---|---|
| a frame shown as it happens, mean | 8,100 (0.17 ms) | 5,700 (0.12) | 21,900 (0.46) | 15,300 (0.32) |
| a frame, the worst of 20 shots | 200,000 (4.2 ms) | 132,000 (2.7) | 404,000 (8.4) | 326,000 (6.8) |
| a shot run to rest (16 balls, 5.6 s of play) | 2.56 M (53 ms) | 1.67 M (35) | 5.16 M (108) | 4.21 M (88) |
| the 8-ball break, to rest | 19.9 M (415 ms) | 14.3 M (298) | 56.7 M (1.18 s) | 43.4 M (0.90 s) |
| the break's worst frame | 6.7 M (140 ms) | 4.8 M (99) | 20.5 M (426) | 17.0 M (353) |

What that means for the app:

- **Shown as it happens**, a shot fits a frame with room to spare --
  except the break, whose rack is solved in one frame. A shot is
  decided entirely at the strike, so the app computes it ahead, while
  the cue's stroke is drawn, and then shows it frame by frame
  ([billiards_app.md](billiards_app.md), "How it is built"). That
  hides the break and gives a replay for nothing.
- **The AI** runs its candidate shots to rest: at 53 ms a shot on
  zeitlos32p it can try twenty to sixty in the one to three seconds it
  thinks. Phase 4 will simulate a candidate with only the balls it can
  involve, and stop early once a shot has clearly failed.

`make rvprof` prints the instructions spent in each function.

## To tune on the board

These are numbers from the literature that only playing will confirm:
the rolling resistance (how far a lag goes), the cushion restitution
(0.60 of the normal speed back, straight in, at 1.5 m/s), the break
(0.7 balls down at 11 m/s), the pocket points' rounding, and the
spin's decay.

## Sources

- R. Leckie and M. Greenspan, *An event-based pool physics simulator*
  (2006): the states and their equations of motion, the cue strike.
- D. Alciatore, *The Illustrated Principles of Pool and Billiards* and
  his technical proofs (billiards.colostate.edu): throw and its
  friction coefficient, squirt, the 30&deg; and 90&deg; rules.
- I. Han, *Dynamics in carom and three cushion billiards* (2005): the
  cushion impulse.
- K. H. Hunt and F. R. E. Crossley, *Coefficient of restitution
  interpreted as damping in vibroimpact* (1975): the damping of the
  Hertz contact.
- WPA equipment specifications and the WPBSA pocket template: the
  tables.
- pooltool (E. Kiefl), for the shape of an event-driven billiards
  simulator and its default constants.

None of their code is used.
