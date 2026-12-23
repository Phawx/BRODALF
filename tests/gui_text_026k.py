#!/usr/bin/env python3
"""The serious fixes of 0.26.0 that held only in part, the window app's
side, checked in the source (the window app is built and run under Wine).
Each block names the fix.

4   a drive that may share a disk with another, last read by an older
    BRODALF: its notes say so, and the headline is not green until it was
    plugged in once.
20  a drive found wiped: its card says "Looks wiped" and not only that it is
    not plugged in, and the main button sets it up again.
W5  a drive on the same disk as a drive set up before it is left out of
    "every drive" and of the main button only while it adds nothing: not
    when the other is unplugged, full, or takes fewer of the files.
Every new text has German and Spanish.

Usage: gui_text_026k.py <source folder>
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


def translated(msgid_start, name):
    """German and Spanish have the text that starts so, translated."""
    for code in ("de", "es"):
        hits = [e for k, e in PO[code].items() if k.startswith(msgid_start)]
        if not hits:
            bad("%s: gui/lang/%s.po lacks %r" % (name, code, msgid_start[:60]))
        elif not all(v for v in hits[0].msgstr.values()) or not hits[0].msgstr:
            bad("%s: gui/lang/%s.po does not translate %r" % (name, code, msgid_start[:60]))


# ---- 4 ----------------------------------------------------------------------------------------------
has(body("count_note"), "d->maybe_same_disk", "count_note", "4")
has(body("drive_problems"), "d->maybe_same_disk", "drive_problems", "4")
has(main, "f->risk.files_at_risk == 0 && doubt_name[0]", "the headline", "4")
translated("It may be on the same disk as %ls: their disks have the same ID", "4")
translated("it may be on the same disk as %ls: plug both in at once to tell", "4")
translated("Plug in %ls and %ls at once to be sure of your copies", "4")
translated("%ls may be on the same disk as %ls: their disks have the same ID", "4")

# ---- 20 ---------------------------------------------------------------------------------------------
has(body("run_drives"), "bd_media_note_wiped(g_cat)", "run_drives", "20")
card = body("card_state")
has(card, "d->uncounted == 5", "card_state", "20")
if not 0 <= card.find("d->uncounted == 5") < card.find('T(L"Not plugged in")'):
    bad("20: the card says Not plugged in before that it looks wiped")
has(body("count_note"), "d->uncounted == 5", "count_note", "20")
has(body("count_note"), "d->maybe_wiped", "count_note", "20")
has(body("header_next"), "case NEXT_WIPED:", "header_next", "20")
translated("Its copies do not count: its disk was found without its BRODALF folder", "20")
translated("Where it was last seen, there is no BRODALF folder now", "20")
translated("Looks wiped", "20")
translated("%ls looks wiped: its disk is there, but without its BRODALF folder", "20")
translated("Set it up again...", "20")

# ---- W5 ---------------------------------------------------------------------------------------------
adds = body("disk_adds_nothing")
has(adds, "helps_now(d)", "disk_adds_nothing", "W5")
has(body("helps_now"), "g->fit.files_short_fit", "helps_now", "W5")
has(body("left_out_why"), "disk_adds_nothing(d)", "left_out_why", "W5")
lacks(body("left_out_why"), "disk_counted_elsewhere(d)", "left_out_why", "W5")
has(main[main.find("/* Nor one on the disk of a drive set up before it"):][:400], "!disk_adds_nothing(d)",
    "the main button's choice", "W5")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
