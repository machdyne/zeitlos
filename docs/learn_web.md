# learn in a web browser

[learn](learn.md) in a web page: [learn on Linux](learn_linux.md) --
`linux/main.c` and `linux/lplat_linux.c`, and under them the code the
board runs -- built with Emscripten into WebAssembly. The page shows
the same screens, lessons and figures as Zeitlos, drawn the same way (a
page of one bit a pixel, scaled by a whole number to the browser's
window), so anyone can read the Ark's courses without a board or a
Linux computer.

The Ark publishes it on GitHub Pages with its courses and this tree's
(`sw/data/learn/edu-zeitlos`, "Using Zeitlos" in the catalogue), each
pack in `/ark/NAME` as on the board in `/opt/ark/NAME`:

    https://machdyne.github.io/ark/edu/learn/
    https://machdyne.github.io/ark/edu/learn/?course=math-3     one course, opened at once
    https://machdyne.github.io/ark/edu/learn/?course=zeit-start
    ...?lesson=math-3/fractions/comparing/same-denominator      one lesson, opened at once
    ...?light                                                  the light theme
    ...?quiet                                                  no speech

While a lesson is open, the page keeps its link in the address bar
(`?lesson=ID`, learn's id of the lesson: lplat's `showing`, the page's
`Module.learnShowing`), so a learner can copy it and share it; leaving
the lesson takes it out again. learn-linux opens a lesson the same way:
`--lesson ID` with its course.

The page around learn -- the courses, how they are fetched, the
workflow that builds and publishes it all -- is in the Ark,
`edu/learn/` (its README.md).

## Building

```
make -C sw/apps/learn web          # -> sw/apps/learn/web/out/learn.js, learn.wasm
```

It needs Emscripten (`emcc`) and Python 3. SDL2 is Emscripten's own
port (`-sUSE_SDL=2`), fetched by `emcc` the first time. With Ubuntu's
`emscripten` package (3.1.6, as the Ark's workflow uses it) two things
need help: its cache is frozen, and its SDL2 port's download no longer
matches its hash:

```
{ sed 's/FROZEN_CACHE = True/FROZEN_CACHE = False/' /usr/share/emscripten/.emscripten; echo; echo "CACHE = '$HOME/.emcache'"; } > ~/.emscripten
git clone --depth 1 -b release-2.0.20 https://github.com/libsdl-org/SDL ~/SDL2-src
export EM_CONFIG=~/.emscripten EMCC_LOCAL_PORTS=sdl2=$HOME/SDL2-src
```

With the official emsdk neither is needed.

## What is different from learn-linux

`#ifdef __EMSCRIPTEN__` in the two files, and `web/web.c` (`web/web.h`)
for what the browser does:

- **Waiting.** learn-linux's loops wait on SDL (`SDL_WaitEvent`, in the
  main loop and in its boxes). Built with Asyncify, a wait gives the
  browser its turn and comes back, so the code stays as it is; while
  learn is busy (finding courses, opening one) the main loop gives the
  browser a turn each pass (`web_yield`) so the page still draws.
- **Courses.** The page makes the packs in `/ark` (`/ark/edu`,
  `/ark/edu-zeitlos`) before learn starts, and learn is given `/ark`:
  every course's folders and files, each `course.cfg` filled in (the
  catalogue reads only those), the rest empty. When learn first lists
  or reads in a course, `web_need()` asks the page to fetch that
  course's files (one JSON file) and fill them in, then the read goes
  on. Only that call waits on the network, and only once a course.
- **Learners and progress** are `/data/learn` (`--data`), kept in the
  browser's IndexedDB: the page writes them out shortly after learn
  writes (`web_saved`).
- **Speech** is the browser's (`speechSynthesis`), in the course's
  language.
- **Links** to web pages open in a new tab.
- **Keys.** The browser keeps Ctrl+T, Ctrl+Q and Ctrl+= for itself, so
  Alt works as well as Ctrl for the theme and the size; F11 is the
  browser's full screen. F1-F10, Backspace and Tab are learn's.
- **The size.** A page pixel is at least a CSS pixel
  (`devicePixelRatio`): on a phone the page is narrow, as learn lays it
  out for any window.
- **Leaving.** Esc on learn's first page closes learn; in a browser the
  page starts it again.
- **Phones and tablets**: taps are the mouse; a ⌨ button in the corner
  brings up the screen's keyboard for typing answers and names.

The program starts with `main(void)`, whose arguments come from the
page (`Module.learnArgs`): the same options as learn-linux.
