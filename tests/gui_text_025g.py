#!/usr/bin/env python3
"""Critique of 0.25.0, helper g: the window app's side. Each block is named
by the critique's number.

1   a backup root held after root-move (its skip list cannot follow its
    files) is named in the window app's words, in German and Spanish: the
    backup's line that leaves it out, the Next backup tab's list of roots
    left out, and the verdict when the files short of copies wait for it.
21  the scan line for a renamed left-out file whose history could not
    follow it is in the window app's words, in German and Spanish.

Usage: gui_text_025g.py <source folder>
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
backup = read("src", "backup.c")


def table(name):
    block = main[main.index(name + "[] = {"):]
    block = block[:block.index("\n};")]
    out = []
    for m in re.finditer(r'\{\s*((?:"(?:[^"\\]|\\.)*"\s*)+),\s*(NULL|N_\(\s*((?:L"(?:[^"\\]|\\.)*"\s*)+)\))', block):
        out.append((c_strings(m.group(1)), c_strings(m.group(3)) if m.group(3) else None))
    return out


lines = table("g_core_lines")
errs = table("g_core_errs")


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


def po_has(po, msgid):
    text = read("gui", "lang", po)
    for m in re.finditer(r'msgid ((?:".*"\n)+)msgstr ((?:".*"\n)+)', text):
        if c_strings(m.group(1)) == msgid:
            return c_strings(m.group(2)) != ""
    return False


def fill(fmt):
    fmt = re.sub(r"%ll[du]|%lld|%d|%zu", "17494", fmt)
    return re.sub(r"%(\.\*)?s", "/home/me/Some folder", fmt)


def check(what, fmt, entries, word):
    msg = fill(fmt)
    hit = next(((p, say) for p, say in entries if core_match(p, msg)), None)
    if not hit:
        bad("%s: the window app has no words for %r" % (what, msg))
        return
    if not hit[1] or word not in hit[1]:
        bad("%s: %r is matched by another line: %r" % (what, msg, hit))
        return
    for po in ("de.po", "es.po"):
        if not po_has(po, hit[1]):
            bad("%s: %s has no translation of %r" % (what, po, hit[1]))


def branch_texts(func_start, cond):
    """The T(L"...") texts of the branch of the function starting at func_start whose test has cond."""
    f = main[main.index(func_start):]
    f = f[:f.index("\n}\n")]
    if cond not in f:
        return None
    part = f[f.index(cond):]
    part = re.split(r"\n\s*else", part[len(cond):], maxsplit=1)[0]
    return [c_strings(m.group(1)) for m in re.finditer(r'T\(((?:L"(?:[^"\\]|\\.)*"\s*)+)\)', part)]


# ---- 1: a root held after root-move.
logs = [c_strings(m.group(1)) for m in re.finditer(r'bd_logf\(log, log_ctx,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', backup)]
fmts = [f for f in logs if "it was pointed at a folder where its files are not as they were" in f]
if not fmts:
    bad("1: src/backup.c has no line that leaves out a root held after root-move")
else:
    check("1 backup line", fmts[0], lines, "Change where a backup root is")
for where, start, cond in (("Next backup list", "static int left_out_line_cb(", "r->why == BD_ROOT_SKIP_AWAY"),
                           ("verdict", "static void fill_verdict(", "f->away_why == BD_ROOT_SKIP_AWAY")):
    if start not in main:
        start = None
    texts = branch_texts(start, cond) if start else None
    if texts is None and where == "verdict":
        # The verdict is filled where the other away_why words are.
        i = main.rfind(cond)
        texts = None
        if i >= 0:
            part = re.split(r"\n\s*else", main[i + len(cond):], maxsplit=1)[0]
            # TN(n, one, many): the button under it asks where the files are.
            texts = [c_strings(m.group(1)) for m in re.finditer(r'((?:L"(?:[^"\\]|\\.)*"\s*)+)[,)]', part)]
    if not texts:
        bad("1: the %s does not name a root held after root-move" % where)
        continue
    for t in texts:
        ask = "Say where they are now" if where == "verdict" else "Change where a backup root is"
        if ask not in t or "What to leave out" not in t:
            bad("1: the %s does not give the way on: %r" % (where, t))
        for po in ("de.po", "es.po"):
            if t not in read("gui", "lang", po) if where == "verdict" else not po_has(po, t):
                bad("1: %s has no translation of %r" % (po, t))

# ---- 21: a left-out file's history that could not follow it.
logs = [c_strings(m.group(1)) for m in re.finditer(r'bd_logf\(log, log_ctx,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', scan)]
fmts = [f for f in logs if "could not move its history" in f]
if not fmts:
    bad("21: src/scan.c has no line for a left-out file whose history could not follow it")
else:
    check("21", fmts[0], lines, "copies stay")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
