/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * learn in a web browser (docs/learn_web.md): learn-linux's window and
 * files (linux/main.c, linux/lplat_linux.c) built with Emscripten, and
 * these few things the browser does for it. The page around it (the
 * Ark's edu/learn/) puts the courses in /ark/edu as a skeleton -- every
 * folder and file, only course.cfg filled -- and fills a course's files
 * when learn first looks into it; /data is kept in the browser
 * (IndexedDB).
 */

#ifndef LEARN_WEB_H
#define LEARN_WEB_H

#include <stdbool.h>

// a path of this machine's (/ark/edu/...) about to be read or listed:
// its course's files fetched first if they are not here yet (the page's
// Module.learnPending / learnFetch). False if they could not be fetched.
bool web_need(const char *path);

// learners or progress written: kept in the browser soon after
void web_saved(void);

// a link to a web page: a new tab
void web_open(const char *url);

// speech: the browser's (speechSynthesis), if it has it
bool web_speech(void);
void web_say(const char *text);
void web_hush(void);
bool web_speaking(void);		// said or still to say

// CSS pixels a page pixel at least (devicePixelRatio, rounded down)
int web_min_scale(void);

// learn was closed (Esc on its first page): kept, then the page starts it again
void web_closed(void);

// learn-linux's command line, from the page (Module.learnArgs); argv[0] "learn"
int web_args(char **argv, int max);

// the lesson on the screen, by id, or "" (the page's Module.learnShowing:
// it keeps the address a link to the lesson, ?lesson=ID)
void web_showing(const char *lesson_id);

// a moment for the browser: it draws, its events come in
void web_yield(void);

#endif
