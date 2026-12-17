#!/usr/bin/env python3
"""Family C of the 0.24.0 fix check (helper h1): the scan lines that U197 and
U202 added are put in the window app's words (g_core_lines in gui/main.c),
and have German and Spanish.

The engine's lines are taken from src/scan.c, filled in with sample paths,
and matched as the window app matches them (core_match), so a change on
either side shows. Usage: gui_text_024h1.py <source folder>
"""
import json
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def c_strings(text):
    """The C string literals in text, adjacent ones joined, unescaped."""
    return "".join(json.loads('"%s"' % s) for s in re.findall(r'L?"((?:[^"\\]|\\.)*)"', text))


main = read("gui", "main.c")
scan = read("src", "scan.c")
block = main[main.index("g_core_lines[] = {"):]
block = block[:block.index("\n};")]
entries = []
for m in re.finditer(r'\{\s*((?:"(?:[^"\\]|\\.)*"\s*)+),\s*(NULL|N_\(\s*((?:L"(?:[^"\\]|\\.)*"\s*)+)\))', block):
    entries.append((c_strings(m.group(1)), c_strings(m.group(3)) if m.group(3) else None))
if len(entries) < 50:
    bad("only %d lines found in g_core_lines" % len(entries))


def core_match(pat, msg):
    """gui/main.c core_match: %p %s %n %e take one or more characters."""
    if not pat:
        return not msg
    if pat[0] == "%" and len(pat) > 1 and pat[1] in "psne":
        for n in range(1, len(msg) + 1):
            if pat[1] == "n" and not msg[n - 1].isdigit():
                break
            if core_match(pat[2:], msg[n:]):
                return True
        return False
    return bool(msg) and pat[0] == msg[0] and core_match(pat[1:], msg[1:])


logs = [c_strings(m.group(1)) for m in re.finditer(r'bd_logf\(log, log_ctx,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', scan)]


def po_has(po, msgid):
    text = read("gui", "lang", po)
    for m in re.finditer(r'msgid ((?:".*"\n)+)msgstr ((?:".*"\n)+)', text):
        if c_strings(m.group(1)) == msgid:
            return c_strings(m.group(2)) != ""
    return False


for phrase, word in (("is now the folder above the one it was", "above"), ("is now a folder inside the one it was", "inside"),
                     ("left out, but outside the backup root now", "set aside"),
                     ("the star on %s is outside the backup root now", "star"),
                     ("is set to be encrypted and is outside the backup root now", "encrypted"),
                     ("is left out, but it is no longer there", "no longer there")):
    fmts = [f for f in logs if phrase in f]
    if not fmts:
        bad("src/scan.c has no scan line with %r" % phrase)
        continue
    msg = re.sub(r"%(\.\*)?s", "R/some folder/x.pw", fmts[0])
    hit = next(((p, say) for p, say in entries if core_match(p, msg)), None)
    if not hit:
        bad("the window app has no words for %r" % msg)
        continue
    if not hit[1] or word not in hit[1]:
        bad("%r is matched by another line: %r" % (msg, hit))
        continue
    for po in ("de.po", "es.po"):
        if not po_has(po, hit[1]):
            bad("%s has no translation of %r" % (po, hit[1]))

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
