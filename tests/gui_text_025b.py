#!/usr/bin/env python3
"""Critique of 0.25.0, helper b: the window app's side of the skip-list
findings. Each block is named by the critique's number.

1   the scan line that holds a backup root pointed where its files are not
    found (root-move) is put in the window app's words, in German and Spanish.
5   a skip list too long to save is refused with its size, in the window app's
    words; the What to leave out dialog sends the whole text (no fixed
    buffer that could cut it).

The engine's lines are taken from src/scan.c, filled in with sample values,
and matched as the window app matches them (core_match).
Usage: gui_text_025b.py <source folder>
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


# ---- 1: the hold after a root-move whose files are not found.
logs = [c_strings(m.group(1)) for m in re.finditer(r'bd_logf\(log, log_ctx,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', scan)]
fmts = [f for f in logs if "it is not scanned or backed up until they can" in f]
if not fmts:
    bad("1: src/scan.c has no scan line that holds a root whose skip lines cannot follow its files")
else:
    check("1", fmts[0], lines, "Change where a backup root is")

# ---- 5: a list too long is refused with its size, never cut.
fails = [c_strings(m.group(1)) for m in re.finditer(r'bd_fail\(cat, BD_ERR_INVALID,\s*((?:"(?:[^"\\]|\\.)*"\s*)+)', scan)]
fmts = [f for f in fails if f.startswith("the skip list is ") and "bytes" in f]
if not fmts:
    bad("5: src/scan.c does not say how long a skip list too long to save is")
else:
    check("5", fmts[0], lines + errs, "Nothing was changed")
if '"the skip list is too long"' in scan:
    bad("5: src/scan.c still refuses a long list without its size")
proc = main[main.index("static INT_PTR CALLBACK skip_proc("):]
proc = proc[:proc.index("\nstatic ")]
if "GetWindowTextLengthW" not in proc or re.search(r"wchar_t \w+\[\d+\];\s*GetDlgItemTextW\(dlg, IDC_SKIP_EDIT", proc):
    bad("5: the What to leave out dialog does not read the whole list")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
