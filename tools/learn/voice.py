#!/usr/bin/env python3
"""
voice.py -- a course's sound clips, made and checked (docs/learn_format.md,
"Sound").

    python3 tools/learn/voice.py COURSE [--lang de] [--model VOICE.onnx] [--whisper MODEL]
                                        [--cards] [--dry-run] [--force]

Every `(sound "FILE")` in the course's lessons whose FILE is missing is
made from its words:

    (card "der Hund" "the dog" (sound "s/der-hund.wav"))      the card's front
    (listen (sound "s/bett.wav") "das Bett")                  the listen's words
    (sound "s/x.wav" "Wie heißt du?")                          words given in it

With --cards, every card of a language course (--lang) gets a
(sound "s/SLUG.wav") first (the lesson files are rewritten: run it on a
clean checkout, and look at `git diff`).

The voice: Piper with --model (a .onnx voice and its .onnx.json beside
it; for German, Thorsten-Voice, whose recordings are CC0). Without one,
espeak-ng stands in -- good enough to try the pipeline, not to ship: such
clips are marked "stand-in" in the report and in media.cfg.

Each clip is loudness-normalised, made 16 kHz mono, dithered and
written as unsigned 8-bit PCM WAV: the samples zv's audio has
(docs/zv.md) and the Zeitlos mixer plays as they are (docs/audio.md).
About 16 KB a second.

The check: with --whisper (a faster-whisper model: a size such as
"small", or a folder), each clip is transcribed in the course's language
and compared with its words. A clip that does not match is made again
(a little slower, another noise scale), up to three times; one that
still does not is reported and not used. The report is
COURSE/voice-report.txt; each clip's line in media.cfg names the voice
and whether it was machine-checked.
"""

import argparse
import difflib
import os
import re
import subprocess
import sys
import tempfile
import unicodedata

SOUND = re.compile(r'\(sound\s+"([^"]+)"(?:\s+"((?:[^"\\]|\\.)*)")?\s*\)')
CARD = re.compile(r'\(card\s+"((?:[^"\\]|\\.)*)"')
LISTEN = re.compile(r'\(listen\s+\(sound\s+"([^"]+)"[^)]*\)\s+"((?:[^"\\]|\\.)*)"')
RATE = 16000


def cfg(course):
    out = {}
    with open(os.path.join(course, 'course.cfg'), encoding='utf-8') as fh:
        for line in fh:
            k, sep, v = line.partition('=')
            if sep and not k.strip().startswith('#'):
                out.setdefault(k.strip(), v.strip())
    return out


def lessons(course):
    for root, dirs, files in os.walk(course):
        dirs[:] = sorted(d for d in dirs if not d.startswith('.') and d != 'lib')
        for f in sorted(files):
            if f.endswith('.md') and f not in ('index.md', 'OUTLINE.md', 'README.md'):
                yield os.path.join(root, f)


def slug(text):
    t = unicodedata.normalize('NFKD', text.lower().replace('ß', 'ss'))
    t = ''.join(c for c in t if not unicodedata.combining(c))
    t = re.sub(r'[^a-z0-9]+', '-', t).strip('-')
    return (t or 'clip')[:40]


def wanted(course):
    """(file, words, where) for every clip the lessons name."""
    out = {}
    for path in lessons(course):
        with open(path, encoding='utf-8') as fh:
            for n, line in enumerate(fh, 1):
                for m in LISTEN.finditer(line):
                    out.setdefault(m.group(1), (m.group(2), '%s:%d' % (path, n)))
                for m in SOUND.finditer(line):
                    words = m.group(2)
                    if not words:
                        c = CARD.search(line)
                        words = c.group(1) if c else None
                    if words:
                        out.setdefault(m.group(1), (words, '%s:%d' % (path, n)))
    return out


def add_card_sounds(course, dry):
    """(sound "s/SLUG.wav") on every card that has none."""
    changed = 0
    for path in lessons(course):
        with open(path, encoding='utf-8') as fh:
            text = fh.read()
        out, n_here = [], 0
        for line in text.split('\n'):
            m = CARD.search(line)
            if m and '(sound ' not in line and line.rstrip().endswith(')'):
                front = m.group(1).split(',')[0].strip()
                line = line.rstrip()[:-1] + ' (sound "s/%s.wav"))' % slug(front)
                n_here += 1
            out.append(line)
        if n_here:
            changed += n_here
            if not dry:
                with open(path + '.new', 'w', encoding='utf-8') as fh:
                    fh.write('\n'.join(out))
                os.replace(path + '.new', path)
    return changed


def synth(words, wav, model, lang, attempt):
    if model:
        scale = [1.0, 1.1, 1.2][attempt]
        noise = [0.667, 0.5, 0.8][attempt]
        r = subprocess.run([sys.executable, '-m', 'piper', '-m', model, '-f', wav,
                            '--length-scale', str(scale), '--noise-scale', str(noise)],
                           input=words, text=True, capture_output=True)
        return r.returncode == 0 and os.path.exists(wav)
    speed = [150, 135, 120][attempt]
    r = subprocess.run(['espeak-ng', '-v', lang, '-s', str(speed), '-w', wav, words], capture_output=True)
    return r.returncode == 0


def to_u8(src, dst):
    """loudness-normalised, 16 kHz mono, dithered, unsigned 8-bit (as zvenc's audio)."""
    r = subprocess.run(['ffmpeg', '-v', 'error', '-y', '-i', src,
                        '-af', 'silenceremove=start_periods=1:start_threshold=-50dB,areverse,'
                               'silenceremove=start_periods=1:start_threshold=-50dB,areverse,'
                               'loudnorm=I=-16:TP=-1.5:LRA=11,aresample=%d:dither_method=triangular' % RATE,
                        '-ac', '1', '-c:a', 'pcm_u8', dst], capture_output=True, text=True)
    return r.returncode == 0


def norm(t):
    t = t.lower().replace('ß', 'ss')
    t = re.sub(r'[^\w\s]', ' ', t)
    return ' '.join(t.split())


class Checker:
    def __init__(self, model, lang):
        from faster_whisper import WhisperModel
        self.m = WhisperModel(model, device='cpu', compute_type='int8')
        self.lang = lang

    def heard(self, wav):
        segs, _ = self.m.transcribe(wav, language=self.lang, beam_size=5, vad_filter=False)
        return ' '.join(s.text for s in segs).strip()


def main():
    ap = argparse.ArgumentParser(description='make and check a course\'s sound clips')
    ap.add_argument('course')
    ap.add_argument('--model', help='Piper voice (.onnx)')
    ap.add_argument('--whisper', help='faster-whisper model (size or folder) to check the clips')
    ap.add_argument('--cards', action='store_true', help='give every card a (sound ...) first')
    ap.add_argument('--dry-run', action='store_true')
    ap.add_argument('--force', action='store_true', help='make clips that are there again')
    ap.add_argument('--lang', help='the language the clips speak (default: course.cfg\'s teaches, else lang), e.g. de')
    ap.add_argument('--accept', type=float, default=0.8, help='how alike heard and written must be (0-1)')
    a = ap.parse_args()
    c = cfg(a.course)
    lang = a.lang or c.get('teaches') or c.get('lang', 'en')
    if a.cards:
        if lang == 'en':
            sys.exit('voice.py: --cards is for a course teaching another language: --lang de (or teaches = de in course.cfg)')
        print('voice.py: %d cards %s a (sound ...)' % (add_card_sounds(a.course, a.dry_run),
              'would get' if a.dry_run else 'got'))
    want = wanted(a.course)
    todo = {f: w for f, w in want.items() if a.force or not os.path.exists(os.path.join(a.course, f))}
    voice = ('Piper, %s' % os.path.basename(a.model)) if a.model else 'espeak-ng (stand-in, not to ship)'
    print('voice.py: %d clips named, %d to make, voice %s%s' % (len(want), len(todo), voice,
          ', checked by Whisper' if a.whisper else ', NOT checked'))
    if a.dry_run or not todo:
        return
    checker = Checker(a.whisper, lang) if a.whisper else None
    report, media, made, failed, total_s = [], [], 0, 0, 0.0
    with tempfile.TemporaryDirectory() as tmp:
        for f, (words, where) in sorted(todo.items()):
            if '..' in f or f.startswith('/'):
                report.append('%s: %s: the path is outside the course' % (where, f))
                failed += 1
                continue
            dst = os.path.join(a.course, f)
            os.makedirs(os.path.dirname(dst) or '.', exist_ok=True)
            ok, heard, score = False, '', 0.0
            for attempt in range(3):
                raw, u8 = os.path.join(tmp, 'raw.wav'), os.path.join(tmp, 'u8.wav')
                if not synth(words, raw, a.model, lang, attempt) or not to_u8(raw, u8):
                    continue
                if checker:
                    heard = checker.heard(u8)
                    score = difflib.SequenceMatcher(None, norm(words), norm(heard)).ratio()
                    if score < a.accept:
                        continue
                os.replace(u8, dst)
                ok = True
                break
            if ok:
                made += 1
                total_s += (os.path.getsize(dst) - 44) / RATE
                media.append('%s = %s, made from the course\'s words; CC0%s' % (
                    f, 'Thorsten-Voice via Piper' if a.model and 'thorsten' in a.model.lower() else voice,
                    '; heard as "%s" by Whisper (%.2f)' % (heard, score) if checker else '; not machine-checked'))
                report.append('ok   %-40s %s%s' % (f, words, ('  -> heard "%s" (%.2f)' % (heard, score)) if checker else ''))
            else:
                failed += 1
                report.append('FAIL %-40s %s  -> heard "%s" (%.2f): not used (%s)' % (f, words, heard, score, where))
    with open(os.path.join(a.course, 'voice-report.txt'), 'w', encoding='utf-8') as fh:
        fh.write('\n'.join(report) + '\n')
    if media:
        with open(os.path.join(a.course, 'media.cfg'), 'a', encoding='utf-8') as fh:
            fh.write('\n'.join(media) + '\n')
    print('voice.py: %d made (%.0f s, about %d KB), %d failed: %s' % (made, total_s, int(total_s * RATE / 1024), failed,
          os.path.join(a.course, 'voice-report.txt')))
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
