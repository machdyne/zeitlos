# Function keys

The function keys mean the same thing in every app.

| Key | Means | |
|---|---|---|
| **F1** | **Help** | the app's help box ([app_help.md](app_help.md)), in a window and in a full-screen window; a screen or full-screen app on the screen toolkit shows its help inside itself, in game mode too ([screen_ui.md](screen_ui.md)); others: **in game mode, nothing** |
| **F2** | **Rename / edit in place** | `files`: rename; `sheet`: edit the cell |
| **F3** | **Search / next** | no search yet: ask what to find (as Ctrl+F); then the next match -- `text`, `sheet`, `web`, `files` |
| **F4** | **The app's prompt** | gives the command or input box the focus -- `sheet`'s command line (and its `/` menu), `slide`'s command line, `web`'s address field; in apps whose prompt always has the focus (`chess`, the casino tables, `basic`, `ask`, `mesh`, `irc`) typing goes there anyway |
| **F5-F8** | **The app's own** | listed in its F1 box -- `web` F5 reload, `files` F5 read the folder again, `sheet` F5 chart, `bench` F5/F6, `midi` F5-F7, `mesh` F5/F6, `chip8` F5-F8, `slide` F5 show, F6 all cards, F7 the deck as an app, `backup` F5 look at the drive again, `learn` F5 a hint, F6 read the step aloud, F7 report a mistake, F8 skip to the next step (in a lesson, the answer box too; L on the home screen changes learner, F3 finds a course, B browses: questions shown answered, W their mistakes and hints), `pix` F5 play (Shift: the animation), F6 onion skin, F7 fewer colours, F8 the palette |
| **F9** | **Reserved** | bound by nothing, for later |
| **F10** | **Colour** | a screen app on the arcade runtime: colour on or off -- in the window the colour window ([color.md](color.md)), full screen game mode's colour (as C); a dual app ([app_kinds.md](app_kinds.md)): its 320x240 colour screen and back to its desktop window; `mausrun` as a screen app (it is always full screen); the colour titlebar icon (a rainbow) does the same; `learn`: a lesson's figure in colour or not ([learn_figures.md](learn_figures.md#colour)); `cinema`: a colour film's colours in the window or not ([cinema_app.md](cinema_app.md)); with Super, wm's desktop colour on or off ([color.md](color.md#desktop-colour)); bound by nothing else |
| **F11** | **Full screen** | a resizable window (a desktop app): full screen -- the whole screen, no titlebar, no dock (wm does it); a screen app: the window or game mode ([app_kinds.md](app_kinds.md)) |
| **F12** | **App home / reserved** | back to where the app starts -- `term` (disconnect, the welcome panel), `web` (the page it started with, or the bookmarks), `files` (the folder it started in); elsewhere reserved |

A key with a meaning is that meaning or nothing: an app that has no
use for it leaves it unbound rather than giving it another job.

In code the meanings have names (`sw/common/zkbd.h`): `Z_KEY_HELP`,
`Z_KEY_RENAME`, `Z_KEY_FIND`, `Z_KEY_PROMPT`, `Z_KEY_COLOUR`,
`Z_KEY_FULL_SCREEN`, `Z_KEY_APP_HOME`. `tools/check_fkeys.py` runs with
every apps build and fails it for a meaning key bound by number,
anything on F9, F10 outside the runtime (or listed as anything but
colour),
F12 outside the apps with a home, or a help text that puts full screen
on another key.

## term

`term` is the exception: it sends F1-F10 to the program running in it
(as the usual VT sequences) instead of interpreting them, connected or
not. Its welcome panel shows what there is to know, so it has no help
box. F11 is wm's (full screen, as for any window) and F12 is term's
home: disconnect, back to the welcome panel -- from anywhere, whatever
the far end is doing. Somewhere new is typed on the welcome panel (or
its OPEN button), so F12 and then typing is how you go elsewhere.

## Full screen (F11)

**Windows.** F11 on a resizable window is wm's: the window takes the
whole screen (or as much of it as the app's size limit allows, centred),
its titlebar goes and the dock hides. **F11 or Esc** brings it back --
Esc so that nobody who pressed F11 by accident is stuck without knowing
the key. While a window is full screen Esc is wm's; the app gets it
again once the window is back. Help boxes and other dialogs open over a
full-screen window as over any other.

The app is told through the usual rect messages: the top bit of their
`h` says there is no titlebar (`Z_WM_RECT_BARE`), `z_win_parse_rect()`
keeps it in `z_win_t.bare`, and `z_win_content_rect()` (zwin.c) then
starts the content at the top edge. Apps need no code for it.

**Game mode.** An app with a game mode -- `space3d`, `chess`, `mahjong`,
`billiards`, the casino
tables, `kidgames`, `basic`, `chip8`, `snake`, `blocks`, `bricks` --
creates its window with `Z_WIN_FLAG_GAME_MODE`, and F11 goes to it: game
mode, and F11 again back to the window. Esc leaves game mode too, armed
on release; where a game has screens inside it, Esc goes up one level at
a time (`kidgames`: a game, then the menu). `basic` keeps Esc for BASIC
(it stops a program), so F11 is its way out. In game mode F1 does
nothing. Apps keep the mode they start in.

`mausrun` is always in game mode; Esc pauses a level, again goes to its menu, and on the menu quits.

## The prompt (F4) and the `/` menu

Apps here have no drop-down menus. Many have a command or input line
instead, and pressing `/` at the start of it opens a selectable menu of
its commands (`sheet`, `slide`; new apps follow). F4 gives that line the focus
from anywhere in the app.

Where the line has to be opened first, `/` opens it too, so F4 and `/`
mean the same thing from the app's main view: `sheet` (where the menu
*is* the prompt), `slide` (the command line; `/` or F4 again on the
empty line opens the menu). They differ only where `/` is something you
type -- a text box -- and there F4 still works. (`sheet` is the
exception: while a cell is being edited F4 does nothing; Enter or Esc
first.)

## What changed (0.0.7)

| App | Before | Now |
|---|---|---|
| `space3d`, `chess`, `blackjack`, `craps`, `poker`, `roulette`, `slots`, `kidgames`, `snake`, `blocks`, `bricks` | full screen on F2 | F11 |
| `basic`, `chip8` | full screen on F6 | F11 |
| every resizable window | Alt+= maximize only | F11 full screen (Alt+= still maximizes) |
| `chess`, the casino tables | F1 in game mode: a rolling help line | a help box on the desktop face, the screen's help on the screen face (they are dual apps) |
| `chip8` | F1-F3 scale, F4 profile, F6 game mode, F7/F8 speed, F9 screenshot, F10 debugger, F11 step, F12 run/pause | F1 help, F5 reset (Shift: profile), F6 scale (Shift: greys), F7 debugger (Shift: screenshot), F8 run/pause (Shift: step), - = speed, F11 game mode |
| `term` | F1 help box on the panel, F11 the Open bar | F1-F10 to the program; F11 full screen; Open bar by typing on the panel |
| `midi` | F2 drums, F3 mono, F4 panic | F5, F6, F7 |
| `mesh` | F2 console log, F4 notifications | F5, F6 |
| `sheet` | F10 chart | F5; F4 the command line |
| `files` | -- | F3 find, F5 read again, F12 home |
| `web` | -- | F4 address, F5 reload, F12 home |
| `learn` (0.0.8) | H hint, S say, M mistake (letters, so not while typing an answer); F5 change learner | F5 hint, F6 say, F7 mistake (H, S, M still work outside an answer box), F8 skip; L change learner; B browse mode, W in it a question's mistakes and hints (letters: not while typing an answer) |
| `info` | no help | F1 help box |
