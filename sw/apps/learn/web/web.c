/*
 * Zeitlos
 * Copyright (c) 2026 Lone Dynamics Corporation. All rights reserved.
 *
 * learn in a web browser -- what the browser does for it (web.h).
 */

#include <emscripten.h>
#include "web.h"

EM_JS(int, js_pending, (const char *p), {
	return Module.learnPending ? (Module.learnPending(UTF8ToString(p)) ? 1 : 0) : 0;
});

EM_ASYNC_JS(int, js_fetch, (const char *p), {
	try { return (await Module.learnFetch(UTF8ToString(p))) ? 1 : 0; }
	catch (e) { console.error(e); return 0; }
});

// js_fetch always gives the browser a turn (Asyncify): only when needed
bool web_need(const char *path) {
	if (!js_pending(path)) return true;
	return js_fetch(path) != 0;
}

EM_JS(void, web_saved, (void), {
	if (Module.learnSaved) Module.learnSaved();
});

EM_JS(void, web_open, (const char *url), {
	window.open(UTF8ToString(url), "_blank", "noopener");
});

EM_JS(int, js_speech, (void), {
	return typeof speechSynthesis !== "undefined" && typeof SpeechSynthesisUtterance !== "undefined" ? 1 : 0;
});

bool web_speech(void) { return js_speech() != 0; }

EM_JS(void, web_say, (const char *text), {
	try {
		speechSynthesis.cancel();
		var u = new SpeechSynthesisUtterance(UTF8ToString(text));
		if (Module.learnLang) u.lang = Module.learnLang;
		speechSynthesis.speak(u);
	} catch (e) { }
});

EM_JS(int, js_speaking, (void), {
	try { return speechSynthesis.speaking || speechSynthesis.pending ? 1 : 0; } catch (e) { return 0; }
});

bool web_speaking(void) { return js_speaking() != 0; }

EM_JS(void, web_hush, (void), {
	try { speechSynthesis.cancel(); } catch (e) { }
});

EM_JS(int, web_min_scale, (void), {
	var r = Math.floor(window.devicePixelRatio || 1);
	return r < 1 ? 1 : r > 6 ? 6 : r;
});

EM_JS(void, web_closed, (void), {
	if (Module.learnClosed) Module.learnClosed(); else location.reload();
});

void web_yield(void) { emscripten_sleep(0); }

EM_JS(void, web_showing, (const char *id), {
	if (Module.learnShowing) Module.learnShowing(UTF8ToString(id));
});

// the page's arguments, one a line
EM_JS(char *, js_args, (void), {
	var a = (Module.learnArgs || []).join("\n");
	var n = lengthBytesUTF8(a) + 1, p = _malloc(n);
	stringToUTF8(a, p, n);
	return p;
});

int web_args(char **argv, int max) {
	int argc = 0;
	argv[argc++] = "learn";
	char *s = js_args();
	while (s && *s && argc < max - 1) {
		argv[argc++] = s;
		while (*s && *s != '\n') s++;
		if (*s) *s++ = 0;
	}
	argv[argc] = 0;
	return argc;
}
