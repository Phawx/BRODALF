#!/usr/bin/env python3
"""Group D of the 0.24.0 fix check: the window app's side, checked in the
source (MinGW and Wine are not used here; the window app is checked under
Wine and on Windows separately). The engine's side of the same findings is
in cli_fixes_024d.py. Usage: gui_text_024d.py <source folder>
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


# U189: a check cut short by an unplug says to run the check again. The
# engine's own drive-gone status keeps the 2 that the caller passes for a
# check, and that status alone (the drive back by the end) counts as gone.
rs = body("report_status")
m = re.search(r"case BD_ERR_DRIVE_GONE:(.*?)break;", rs, re.S)
if not m or "if (!drive_gone) drive_gone = 1;" not in m.group(1):
    bad("U189: report_status's BD_ERR_DRIVE_GONE writes over the 2 a check passes")
if re.search(r"case BD_ERR_DRIVE_GONE:\s*drive_gone = 1;", rs):
    bad("U189: report_status still sets drive_gone = 1 for every job")
has(main, "job_drive_gone(j) || j->status == BD_ERR_DRIVE_GONE\n                                  ? (j->kind == JOB_CHECK || j->kind == JOB_VERIFY ? 2 : 1)",
    "the job's end", "U189")
has(rs, 'drive_gone == 2 ? T(L"What was read back until then is kept. Plug the drive back in and run the check again.")',
    "report_status", "U189")

if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
