#!/usr/bin/env python3
"""Helper e of the fixes for the 0.25.0 critique: the window app's side,
checked in the source (the window app is checked under Wine and on Windows
separately). The engine's side is in cli_fixes_025e.py.
Usage: gui_text_025e.py <source folder>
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


def po_has(lang, msgid):
    """The .po for lang translates msgid (not left empty)."""
    po = read("gui", "lang", lang + ".po")
    e = msgid.replace("\\", "\\\\").replace('"', '\\"')
    m = re.search(r'msgid (?:""\n)?"%s"\nmsgstr (""\n)?"([^"\n]|\\")+' % re.escape(e), po)
    if not m:
        bad("W6: %s.po does not translate %r" % (lang, msgid))


# W6: "Put the good copy back in its place" renames the damaged file only once
# the good copy is restored and checked; a restore that fails leaves the
# damaged file where it was, and the end dialog and "Show what went wrong"
# say what became of it.
rd = body("restore_damaged")
if "MoveFileW" in rd:
    bad("W6: restore_damaged still renames the damaged file before the restore job runs")
pb = body("put_back_good_copy")
if pb:
    r = pb.find("bd_restore_version_ex")
    chk = pb.find("bd_damaged_good_at")
    mv = pb.find("MoveFileW(full, aside)")
    if r < 0 or chk < 0 or mv < 0 or not (r < chk < mv):
        bad("W6: put_back_good_copy must restore, then check, then rename the damaged file (in that order)")
    if "DeleteFile" in pb:
        bad("W6: put_back_good_copy deletes a file; nothing is ever deleted")
    if "report_wide" not in pb:
        bad("W6: put_back_good_copy does not tell \"Show what went wrong\" what became of the damaged file")
rj = main[main.find("case JOB_RESTORE: {"):]
rj = rj[:rj.find("\n    }\n    }\n")]
if "put_back_good_copy(" not in rj or "put_back_say(" not in rj:
    bad("W6: the restore job does not put the good copy back through put_back_good_copy and say how it went")
for words in ('The damaged file was kept beside it, renamed to "%ls".',
              "The damaged file was left in its place, as it was.",
              "What the restore wrote is in %ls.",
              "The copy restored does not match the good contents, so the damaged file was left in its place; that copy is in %ls.",
              "The damaged file could not be renamed, so it was left in its place; the good copy is in %ls.",
              'The damaged file was renamed to "%ls", but the good copy could not be put in its place: it is in %ls.'):
    if words.replace('"', '\\"') not in main:
        bad("W6: gui/main.c lacks %r" % words)
    for lang in ("de", "es"):
        po_has(lang, words)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
