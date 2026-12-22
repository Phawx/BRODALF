#!/usr/bin/env python3
"""Helper e of the 0.26.0 critique: the window app. The window only builds
for Windows, so these checks read its source; each was also looked at under
Wine. Each block is named by the critique's finding number.

Usage: gui_text_026e.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
# String literals split over lines are put together, so a text is found whole.
flat = re.sub(r'"\s*\n\s*L"', "", main)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name, src=None):
    """The source of a function (its definition, not a declaration)."""
    for m in re.finditer(r"(?m)^[A-Za-z_][^\n;=]*\b%s\([^;{]*\)\s*\n\{" % re.escape(name), src or flat):
        end = (src or flat).find("\n}\n", m.end())
        return (src or flat)[m.start():end]
    bad("no function %s in gui/main.c" % name)
    return ""


def says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") not in flat:
            bad("%s: the window does not say %r" % (tag, t))


def not_says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") in flat:
            bad("%s: the window still says %r" % (tag, t))


# 15: plain copies of every version, and on lost drives, are named.
says("15", "Copies of earlier versions and of deleted files are counted too.")
if "lost_why" not in body("plain_on_cb"):
    bad("15: the drives with plain copies do not say which are marked lost")

# 16: a lost drive's copies of the database are named too.
if re.search(r"if \(m->lost_ms\) return 0;", body("earlier_cb")):
    bad("16: a lost drive is left out of those an earlier passphrase opens")

# 17: the bars take each drive's own unread copies from the engine.
hp = body("header_bar_pieces")
if "sd->files_unread" not in hp or "weight" in hp:
    bad("17: the bars do not show each drive's own copies not read back")
says("17", "Not read back yet on: %ls.")

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all e window-app checks passed")
