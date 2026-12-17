#!/usr/bin/env python3
"""Family L of the 0.23.0 full pass (round 2): the window app's counts and
wording, checked in the source.

The window app is checked by hand under Wine as well; these checks keep the
wording from sliding back. Usage: gui_text_023l.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
failures = []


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


# U25: files the scan could not read are counted in the backup's summary and
# log, and no drive or verdict calls everything up to date while there are some.
has(main, "f->not_read = bd_files_unread(g_cat, NULL, NULL);", "read_figures", "U25")
has(body("say_not_read"), "could not be read by the scan", "say_not_read", "U25")
has(main, '"not backed up: the scan could not read %p"', "core lines", "U25")
if body("run_backup_many").count("say_not_read(") != 1:
    bad("U25: a backup to several drives does not say what the scan could not read")
if body("worker").count("say_not_read(j, bs.files_unread)") != 1:
    bad("U25: a backup to one drive does not say what the scan could not read")
has(main, "bs.newest_list_failed + bs.files_unread;", "the backup's problems", "U25")
has(body("card_state"), "g_figs->not_read > 0", "card_state", "U25")
has(main, "} else if (f->risk.files_at_risk == 0 && f->not_read > 0) {", "the verdict", "U25")


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
