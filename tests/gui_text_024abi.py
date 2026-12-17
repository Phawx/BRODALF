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

# U161: a drive folder renamed under any name is neither a new drive nor a
# wiped one (src/media.c: bd_media_init, bd_media_erased and
# bd_media_maybe_erased refuse it, cli_fixes_024abi U161); the app has words
# for the engine's line.
msg = ("%ls holds this database's BRODALF folder under another name, BRODALF\\%ls, and no folder BRODALF\\%ls: its copies "
       "are most likely in it. Rename it back to BRODALF\\%ls and try again. Nothing was done.")
has(main.replace('"\n        L"', ""), msg.replace("\\", "\\\\"), "core lines", "U161")
translated(msg, "U161")
media = read("src", "media.c")
for fn in ("bd_media_maybe_erased", "bd_media_erased", "bd_media_init"):
    m = re.search(r"\n\w[\w \*]*\b%s\([^;{]*\)\s*\{" % fn, media)
    if not m or "renamed" not in media[m.end():media.find("\n}", m.end())]:
        bad("U161: %s does not look for this database's renamed folder" % fn)

# U176: an extra place where no starred file fits: the Starred tab's row and
# the place's details say why, the job's end and the card speak of the place,
# not of the drives' reserve, and the engine's new lines have the app's words
# (the engine side: cli_fixes_024abi U176).
has(main, 'swprintf(nr, 96, T(L"No room: %lld (%ls)"), (long long)ps.no_room_files, a);', "the extra places list", "U176")
has(main, 'kv_row(lv, KV_FACT, T(L"No room"), L"%ls"', "the place's details", "U176")
has(main, "if (full > 0 && bs.nothing_fits && place) {", "worker", "U176")
has(main, "j->nothing_fit_place ? T(L\"Nothing was copied: no starred file fits on the extra place\")", "job_headline", "U176")
has(main, "tip_line(c->tip, 900, d->secondary ? T(L\"No starred file fits on the extra place", "the card's tip", "U176")
for msg in ("No room: %lld (%ls)", "No room", "Nothing was copied: no starred file fits on the extra place",
            "No starred file fits on %ls: it has %ls free, and BRODALF's own files there (the next copy of the database) take %ls.",
            "The database was not copied to %ls: no starred file fits there.",
            "The database was not copied to the extra place: no starred file fits there."):
    translated(msg, "U176")
translated(" No starred file fits on this extra place after the room BRODALF's own files take there: %lld file (%ls) waits "
           "until there is room. Make room there.", "U176", plural=True)

# ---- (new checks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
