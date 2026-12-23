#!/usr/bin/env python3
"""A drive that looks hit by ransomware, one whose copies are gone and one
the newest recovery key does not open yet, in the window app. It only builds
for Windows, so these checks read its source and its .po files; each was
also looked at on Windows.

Usage: gui_text_r2_g2.py <source folder>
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


has(body("drive_snap_cb"), "d->hit = m->hit", "drive_snap_cb", "hit")
# Nothing is written to it, nor is it offered: every place that picks a drive.
has(body("takes_nothing"), "d->hit", "takes_nothing", "hit")
for f in ("offer_drive", "helps_now", "repair_button_text", "show_changed_known", "header_refresh"):
    has(body(f), "takes_nothing(d)", f, "hit")
    lacks(body(f), "!test_holds(d)", f, "hit")
has(body("left_out_why"), "d->hit", "left_out_why", "hit")
# Said first on its card, in the headline, in a bar and in a message.
card = body("card_state")
if not 0 <= card.find("d->hit") < card.find("BD_DRIVE_TEST_FAILED"):
    bad("hit: the card says something else first")
for f in ("card_state", "drive_problems", "count_note", "drive_action", "check_drive", "update_drives_label", "header_refresh"):
    has(body(f), "hit", f, "hit")
after = body("after_drives")
if not 0 <= after.find("say_hit_drives()") < after.find("offer_drive_database("):
    bad("hit: something else is asked before the message to unplug the drive")
has(after, "hit_at(", "after_drives", "hit")
has(body("copy_state_words"), "c->uncounted == 6", "copy_state_words", "hit")
has(body("went_title"), "BD_DRIVE_HIT", "went_title", "hit")
has(body("went_next"), "BD_DRIVE_HIT", "went_next", "hit")
has(body("backup_went"), "bd_media_hit(", "backup_went", "hit")
# A disk with no ID file: what is on it decides what is offered.
has(body("run_drives"), "bd_media_note_unnamed(g_cat, j->no_id[i])", "run_drives", "noid")
has(body("offer_id_missing"), "bd_media_unnamed(", "offer_id_missing", "noid")
has(body("id_missing_choice"), "tc.cButtons = none ? 2 : 3", "id_missing_choice", "noid")
has(body("id_rewrite_ui"), "bd_media_hit(", "id_rewrite_ui", "noid")
if "without its BRODALF folder" in main:
    bad("wiped: a text still says the folder is what counts")
for t in ("Unplug %ls now: it looks hit by ransomware.", "Looks hit by ransomware", "%ls looks hit by ransomware: unplug it now",
          "None of its copies is left, and other files are in their place", "Other files or contents are where its copies were",
          "It is that drive: set it up again", "the newest recovery key does not open it until its next backup"):
    translated(t, "words")
if main.count("opens_with_old_key") < 3:
    bad("key: not in every view of a drive")

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
