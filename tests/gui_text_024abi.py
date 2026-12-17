#!/usr/bin/env python3
"""Fix check of 0.24.0, group abi: the window app's side, checked in the
source (the window app is built and looked at on Windows in CI).

Usage: gui_text_024abi.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(SRC, "tools"))
import lang  # noqa: E402


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []
PO = {}
for code in ("de", "es"):
    PO[code] = {e.msgid: e for e in lang.read_po(os.path.join(SRC, "gui", "lang", code + ".po")) if not e.obsolete}


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def has(text, what, where, name):
    if what not in text:
        bad("%s: %s does not have %r" % (name, where, what))


def lacks(text, what, where, name):
    if what in text:
        bad("%s: %s still has %r" % (name, where, what))


def body(name):
    """The text of one C function in gui/main.c."""
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    depth, i = 0, m.end() - 1
    while i < len(main):
        if main[i] == "{":
            depth += 1
        elif main[i] == "}":
            depth -= 1
            if depth == 0:
                return main[m.start():i + 1]
        i += 1
    return ""


def translated(msgid, name, plural=False):
    """msgid has a German and a Spanish translation (both forms for a plural)."""
    for code, entries in PO.items():
        e = entries.get(msgid)
        if not e or not e.msgstr.get(0) or (plural and (e.plural is None or not e.msgstr.get(1))):
            bad("%s: %s.po lacks %r" % (name, code, msgid[:70]))


# U224, U65: the engine's words for a drive or place that is BRODALF's own
# folder on a drive have the app's words.
for what in ("drive", "place"):
    msg = ("%%ls is BRODALF's own folder on a backup drive, so it cannot be a %s: its copies would be mixed with that "
           "drive's. Nothing was set up." % what)
    has(main.replace('"\n        L"', "").replace('. "\n        L"', ". "), msg, "core lines", "U224")
    translated(msg, "U224")

# ---- (new checks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
