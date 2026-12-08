# settings

Kind: a **desktop app** ([app_kinds.md](app_kinds.md)).

System preferences, and the editor for `/sys/zeitlos.cfg`. `sw/apps/settings`.

A new machine with a card offers three of these once, in
[welcome](welcome_app.md): the keyboard layout, the time zone and the
display colour. It writes the same lines this app does, so anything
chosen there is changed here.

```
> run wm
> run settings
> run settings time          opens on a page: display, mouse, keyboard,
                             time, security, terminal, services or system
```

Categories down the left, each with an icon; the chosen one's settings
on the right, as most systems lay out their preferences:

```
+--------------+-----------------------------------+
| [] Display   | Mouse                             |
| <) Sound     |                                   |
|##Mouse#######| Applied at once, and saved        |
| [] Keyboard  |                                   |
| *  Bluetooth |                                   |
| () Language  |                                   |
| () Date&time | Pointer speed             [<][>]  |
| [] Security  |   +3 faster: x1.68                |
| [] Terminal  |   slower ############..... faster |
| [] Services  |                                   |
| [] System    |                                   |
|              |                                   |
+--------------+-----------------------------------+
```

| page | control | setting (`docs/config.md`) | takes effect |
| --- | --- | --- | --- |
| Display | White / Amber / Green / Paper | `system.video.mode` | immediately, and saved |
| Display | Desktop colours: a list | `system.video.desktop_theme`, `_colour` (and removes `_accents`, `_base`) | within a second, and saved |
| Sound | Sound over HDMI: Turn on / off | `system.video.ddmi_audio` | immediately (socctl's DDMI EN, from the next frame), and saved; the kernel sets it at boot. Only on a bitstream with `GPU_DDMI_AUDIO`; elsewhere the page says so ([ddmi_audio.md](ddmi_audio.md)) |
| Mouse | Pointer speed `<` `>`, and its scale | `system.mouse.speed` | immediately, and saved; the kernel applies it at boot |
| Keyboard | Keyboard layouts: Edit | `system.keyboard.layouts` | the next key pressed |
| Keyboard | Japanese text: Turn on / off | `system.font.japanese` | at once -- `jfont` is started or stopped |
| Bluetooth | Search; the devices; Pair (Cancel), Connect / Disconnect, Forget | none: the pairings are `bt`'s, in `/data/bt/bonds` | at once ([Bluetooth](#bluetooth)) |
| Language | the list + Use this language | `system.language` | windows opened from then on, if the machine was in English; else the next start ([i18n.md](i18n.md)) |
| Date & time | the list + Set time zone; the time now | `system.rtc.timezone` | clock, cal and `date`, within a second |
| Security | Password: Set / Change, Remove | the flash key/value store, not the file | at once |
| Security | Screen lock: Edit | the same | at once: `wm` is told to re-read it |
| Terminal | New terminal windows connect to: Edit | `apps.term.auto_connect` | the next term window |
| Services | BBS, with its zfed node: Turn on / off | cron's jobs `apps.cron.job.fed`, `apps.cron.job.bbs` (`at boot`), in the flash key/value store | at the next start (once the clock is set); Turn on also starts both now |
| Services | Speech: Turn on / off | `system.tts.enabled` | the next start; Turn on also starts `tts` now |
| System | Opens at start: Edit | `system.start` | the next boot: `wm` starts it when boot has finished |
| System | Reload file; what else is in the file | -- | re-reads `/sys/zeitlos.cfg` after editing it elsewhere |

Each value line shows what is in effect, and `(default)` when the file
does not set it.

## Choosing a time zone

A `z_tz_cities[]` city list (`zrtc.h`), in a list box (`z_listbox_t`,
`docs/widgets.md`):

- **Rows:** `UTC`, then every city with its standard offset (marked
  `summer +1` if it has daylight saving), then whole-hour offsets
  `UTC-12` .. `UTC+14`.
- **Selecting only moves the highlight; Set time zone saves.** The button
  is enabled only while the selected zone differs from the one in use,
  and the status line then says "*city* selected -- Set time zone to use
  it". Enter and double-click also save. Browsing with the arrow keys
  must not write the sdcard once per row, which is why selecting alone
  does not save.

  The button exists because a single click used to select, show nothing,
  and leave Enter and double-click -- mentioned nowhere on the panel --
  as the only ways to save. Someone reasonably concluded there were none.
- **Type to jump.** A letter jumps to the first city starting with it
  (**B** is Bangkok), and the same letter again walks on (Beijing,
  Berlin, ...). Letters typed within a second build a prefix (`mun` is
  Munich). On the Date & time page this works wherever the keyboard is
  -- on the categories or on Set -- and moves it to the list.
- **A value with no row** (`UTC+5:30` typed into the file) shows no
  selection, and the line above the list shows it.
- **Tab order.** The list, then Set time zone (skipped while disabled),
  then back to the categories. While the list has focus the arrow keys
  move its selection, and Tab moves on. After Set, focus returns to the
  list.

## Editing the terminal connection

**Edit** opens a text prompt pre-filled with the current value.

- **OK** saves it.
- **`default`** removes the line, so the setting goes back to its default.
  A word is needed for this because the system prompt dialog cannot tell
  an empty field from Cancel.
- **The value is checked before anything is written.** It must start
  with `port`, `serial`, `telnet`, `ssh` or `none`; otherwise a message
  explains, and the file is untouched.

## Services: what runs at start

A switch a service -- **Turn on** saves it and starts it now, if it is
not running; **Turn off** saves it and leaves it running until the next
start (stopping a BBS with callers on it is not a settings page's call):

- **BBS, with its zfed node** (`bbs`, `fed`): two of cron's jobs in the
  flash key/value store, `apps.cron.job.fed` and `apps.cron.job.bbs`,
  each `at boot` ([cron.md](cron.md)) -- so `init` needs nothing new: it
  starts cron when a job exists, and cron starts them once the clock is
  set (`wait_for_ntp`). The board's `bbs.cfg` connects the BBS to fed
  (`fed: fed0`); joining or starting a network is then the BBS's own
  Sysop, Network screen ([quickstart.md](quickstart.md)).
- **Speech** (`tts`): `system.tts.enabled`, which `init` reads.
- **SSH, telnet and HTTP** (`netserve`) is shown, not switched: `init`
  starts it whenever a port is set, in netsettings.

## The Japanese font

Not a prompt but a switch: **Turn on** / **Turn off**. It acts at once.
Turning it on saves `system.font.japanese: yes` and starts `jfont`, so
Japanese draws at 6x12 in the next repaint; turning it off saves `no`
and stops `jfont`, giving back its ~190KB. (`wm` reads the setting only
at boot, so without that the change would wait for a reboot.) See
[text_encoding.md](text_encoding.md), "Japanese".

## Editing the keyboard layouts

**Edit** opens a prompt listing every layout `zkbd` has, taken from its
own table (`z_kbd_layouts[]`), so a newly added layout appears here
with no change to this app. Enter names separated by commas; the first
is the one the machine starts in, and Super+Space steps through them.
Every name is checked, and one that is not a layout is refused with
nothing written. `default` removes the line (US only). See
[keyboard_layouts.md](keyboard_layouts.md).

## It never clobbers the rest of the file

Every change goes through one function, `save()`:

1. **Read** `/sys/zeitlos.cfg` as text.
2. **Rewrite only the lines for that one key** with `z_cfg_text_set()`
   (`sw/common/zcfg.h`).
3. **Write** it back.
4. **Reload** -- ask the kernel to re-read the file.

Everything else is copied back byte for byte: comments, blank lines,
keys this app has never heard of, even lines that are not valid
settings, and CRLF line endings. The status line counts the other
settings in the file, so it is visible that they are being kept.

It deliberately keeps no model of the file to write out. A model only
holds what the app understands, and writing it back is how an editor
loses everything else.

`sw/apps/settings/tests/render.c` checks exactly this against an
in-memory file, through the real app code, and renders the panel.

**The buffers are static, not allocated.** Saving used to `malloc` 8KB
for the new file and read the old one with `fs_mallocfile()`, and on the
device it failed with "out of memory" and wrote nothing. An app's heap
and stack share one allowance (16KB for settings, the default tier,
`docs/executables.md`), and `_sbrk()` (`sw/common/zeitlos.c`) refuses to
grow the heap past the stack pointer. So an allocation that is trivial
on a build machine does not fit. Two 4KB `.bss` buffers
(`Z_CFG_FILE_MAX`) and `fs_read_file()` (`zfsapp.h`) replace them. The
host test used to miss this because the host's `malloc` never fails; it
now counts every allocation `settings.c` makes and fails if saving makes
any.

A file that ends up with no settings keeps a one-line comment rather
than being written empty. `fs_write_file()` reports bytes written, so an
empty write could not be told apart from a failed one. With no sdcard,
the status line says the file could not be written.

## Security: the password and the screen lock

The one section that does not edit `/sys/zeitlos.cfg`: the kernel keeps
the password and the lock policy in the flash key/value store, so they
hold with no card, and changes them only when given the current
password ([security.md](security.md)).

- **Password** shows *not set*, *set*, or *set -- too short for network
  use* (under 10 characters: fine for the screen lock, refused by
  network logins). **Set** / **Change** asks for the current password
  if there is one, then the new one twice; **Remove** asks to confirm,
  then for the current password.
- **Screen lock** shows what is on: *at start*, *after N min idle*,
  *console too*, or *only on Super+L*. **Edit** asks three questions --
  lock at start? how many idle minutes (0 for never, 1440 at most)? the
  serial console too? -- then for the current password.
- **Every password field shows `*`** and is wiped when its dialog
  closes (`z_dialog_prompt_secret()`); the app wipes its own copies
  after each change.
- **After a change, `wm` re-reads the policy** (`Z_WM_LOCK_RELOAD`), so
  a new idle timeout applies at once.
- The buttons are disabled, and the rows say why, on a bitstream that
  cannot write the flash or a kernel without `Z_SYS_AUTH`.

The Security buttons once came up disabled on the board -- empty
boxes, which is how zwidget draws a disabled button -- because
`widgets_init()` zeroed what `read_values()` had just set. Startup is
now one function, `startup()`, that the host test calls too, so it
starts exactly as the app does.

The host test (`tests/render.c`) scripts `Z_SYS_AUTH` and walks every
path: set, a wrong current password, two new passwords that differ,
cancelling, a short password, the policy with good and bad minute
counts and a wrong password, removal, and the read-only and old-kernel
cases -- and renders the section.

## Bluetooth

A client of `bt` ([bluetooth.md](bluetooth.md)), as `bt` typed in a
shell is. The page asks `bt state` every second while it is shown, so
it follows keyboards connecting and going by themselves:

```
Dongle                                           [ Search ]
  Qualcomm (CSR), CSR8510 A10, Bluetooth 4.0, LE
+------------------------------------------------------+
| Rii i8+                   keyboard+mouse  connected  |
| MX Keys Mini           LE keyboard        -52 dBm    |
| Pixel 7                   phone           -70 dBm    |
+------------------------------------------------------+
[ Pair ] [ Disconnect ] [ Forget ]
```

Paired devices first (connected, connecting, or paired), then what the
last search found, with its signal. **Search** looks for five seconds
of Classic and five of LE (**Stop** ends it early); put the keyboard
or mouse in pairing mode first. **Pair** pairs the device selected;
for a keyboard the line under Dongle turns into the passkey, large --
*Type 482913 on the keyboard, then Enter* -- typed on the Bluetooth
keyboard itself. **Cancel** gives the pairing up. Enter or a
double-click on a row pairs a device found, or connects a paired one.

Without a controller the page says so (*none: no USB dongle, and no
ESP32 with Bluetooth*); without `usbx` on the card, that the USB driver
has no Bluetooth; without `bt`, that both must be on the card. On the
ULX3S and Kabellos the ESP32 is the controller when there is no dongle
([bluetooth.md](bluetooth.md#the-esp32-as-a-controller)). If `bt` is on the card and not running, the page
starts it.

Nothing on this page is in `/sys/zeitlos.cfg`.

## Keyboard-only

Fully usable with no pointer.

| | |
|---|---|
| **Up / Down**, Home / End | on the categories: choose a page (it shows at once) |
| **Tab**, Enter, Right | into the page: its first control (Shift+Tab: its last) |
| **Tab / Shift+Tab** | in a page: its controls in turn, and out of either end back to the categories |
| Arrows | in a page: the control before or after; Left from the first goes back |
| **Esc** | back to the categories |
| **Ctrl+PgUp / Ctrl+PgDn** | the page before or after, from anywhere |
| **Enter or Space** | presses the focused button |
| A-Z, 0-9 | on Date & time: jump to a zone, wherever the keyboard is |

The page shown is drawn inverted in the list while the keyboard is
there, and framed while it is in the page.

**F1** shows a short help box ([app_help.md](app_help.md)).

That isn't an afterthought. A settings app reachable only with a mouse
is exactly the wrong thing to have on a machine whose pointer might be
the thing you're trying to fix.

## Display: applied immediately

Choosing a colour applies it there and then and saves it. There is no OK
button: for a setting whose entire effect is visible the instant it
changes, a confirmation step asks the user to commit to something they
can already see.

The selection is set from `z_video_get_mode()` at startup and **read
back after every write**, so the group shows what the display is
actually doing rather than what was asked for. It is only saved if the
readback agrees.

### When the bitstream can't do it

`z_video_mode_present()` (`sw/common/zsoc.h`) checks a signature in the
upper half of the register, not just `z_socctl_present()`. socctl
shipped before the video register existed, so a board can answer the
`ZCTR` magic correctly and still have nothing there.

If the register is absent, the title says so, and a click puts the
selection back. Changing this needs `make flash`, not `make dev-flash`
-- it's an RTL change.

## Resolution

The Display page's second row: a button for each screen mode the machine
has -- 640x480 and 1280x720, and on the 45F/85F boards 800x600,
1024x768, 800x480, 1280x800 and 1920x1080 too
([screen_modes.md](screen_modes.md)). They go four to a row, so a
45F board has two rows of them. Choosing one asks wm
to change to it (`z_screen_set_mode()`); wm asks whether to keep it, and
goes back by itself after fifteen seconds without an answer, so a
display that cannot show a mode never leaves you without a picture. wm
remembers the mode kept, not settings: Ctrl+Super+Esc does the same
from anywhere. On a bitstream without screen modes the row says so, and
has only 640x480.

## Desktop colours: themes

On a board with desktop colour (eight colour planes and the colour
window: the 45F boards), a list under the row holds **Off** and the 21
themes ([color.md](color.md#themes)). The one selected is saved at
once, as the arrows or a click move to it -- a colour scheme is judged
by looking at it, so this list, unlike the others, acts on the
selection. The phosphor theme
is the default and is saved as no line at all; Off writes
`system.video.desktop_colour: no` and keeps the theme for when it is
turned back on. Choosing a theme also removes any custom
`desktop_accents`/`desktop_base`, which would otherwise go on
overriding it; while they are set the row says *custom colours, from
the file*. Elsewhere the row says the board cannot, and there is no list.

## Language

The Language page lists English and every language the card has (the
Languages set, [i18n.md](i18n.md)), each by its own name and its
English one. Moving through the list chooses nothing: a language
changes every window, so it is taken with Enter, a double-click or
**Use this language**, which lights up when the selection is not the
language in use. It writes `system.language` (English as no line at
all).

Every app reads the language as it starts. If the machine was in
English until now, choosing one starts `jfont`, and every window opened
from then on has it; the desktop's own words (wm) follow at the next
start. A second change waits for the next start -- `jfont` keeps the
language it started with, and an app that finds the two differ stays
English rather than show the wrong one. The line under the title says
which.

## Pointer speed

`<` and `>` step through 17 levels, from a quarter of the board's own
speed to nearly four times it, each about a fifth faster than the last:
the row says **Normal**, or how far from it and the factor -- *+3
faster: x1.68*, *-8 slower: x0.25*. Each step applies at once, so the
mouse can be tried straight away; the ends are the ends, without
wrapping. The value saved is the speed in sixteenths
(`system.mouse.speed: 27`); Normal, 16, is saved as no line at all, and a
value typed into the file that is between two levels shows as the
nearer. The kernel sets it again at boot and whenever the file is
reloaded ([user_input.md](user_input.md#pointer-speed)).

The speed is a register of each USB HID port, in both USB cores, so
every board with a mouse port has it -- from bitstreams built after
October 2026. On an older bitstream the row says *fixed on this
bitstream* and the buttons are off: flash the gateware too.

## Not resizable

A preferences panel has no content to reveal.

---

## For developers

`sw/apps/settings/settings.c`. The pages are a table (`pages[]`): a
label, the name `run settings NAME` takes, the line under the title, and
the icon as sixteen strings of `.` and `#`, made into bitmaps at start.
The controls are one array in page order with a `z_widget_set_t` over
each page's slice (`page_first[]`), so a page draws and hit-tests only
its own; a control's index in the array is still its name everywhere
(`activate()`). Tab's stops on a page are worked out each time
(`page_stops()`): on Date & time the zone list first, then every enabled
control -- so a disabled button is never a stop, and the ends lead back
to the categories.

`make -C sw/apps/settings test` runs `tests/render.c`: the real
`settings.c` with a scripted kernel and file -- the categories by mouse
and keyboard, the Tab order of each page, every setting saved and the
rest of the file kept byte for byte -- and writes every page as a
picture (`/tmp/settings-render/s-*.pbm`). It needs
`sysctl vm.mmap_min_addr=0`, and skips without it.

## Implementation notes

### One long panel, before

Until November 2026 every setting was on one fixed panel, 284 by 562
pixels, top to bottom: display, desktop colours, pointer speed,
"Preferences", the time zone list, Reload, Security. Each new setting
made it taller, and the window was already most of the screen's height.
Pages keep each category to what fits, and leave room for more.
