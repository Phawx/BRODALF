#!/usr/bin/env python3
"""Group a of the 0.25.0 critique fixes, the window app's side, checked in
the source (the window app is built and looked at under Wine). Each block
names the critique finding.

C3  setting a disk up again as a drive (wiped, or with its copies) is
    refused when the disk says it is another one.
W2  marking a drive lost names the drives on its disk and asks to mark
    them too; the link stays in the drive's notes.
W4  setting up a wiped drive: the wiped question comes before the name, the
    drive last seen at that folder is the default, and the wipe is said in
    neutral words (not "bad copies").
W5  a drive on the same disk as another drive set up before it is left out
    of "every drive" and of the main button, with the reason.
Every new text has German and Spanish.

Usage: gui_text_025a.py <source folder>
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


# ---- C3 ---------------------------------------------------------------------------------------------
ok = body("setup_again_ok")
has(ok, "bd_media_setup_again_check(g_cat, id, root8, wiped", "setup_again_ok", "C3")
for fn in ("offer_maybe_erased", "id_missing_choice", "offer_erased_drive"):
    has(body(fn), "setup_again_ok(", fn, "C3")
translated("The disk at %ls does not look like %ls, so it was not set up again", "C3")
translated("The disk at %ls holds an older drive ID file of %ls", "C3")

# ---- W2 ---------------------------------------------------------------------------------------------
lost = body("mark_lost_ui")
has(lost, "bd_media_disk_partners(g_cat, d->id", "mark_lost_ui", "W2")
has(lost, "same_disk_lost", "mark_lost_ui", "W2")
has(lost, 'L"Mark it too"', "mark_lost_ui", "W2")
has(body("count_note"), "same_disk_lost", "count_note", "W2")
translated("It is on the same disk as the drive %ls. If the whole disk is lost or broken", "W2")
translated("Mark %ls %ls too?", "W2")
translated("Mark it too", "W2")
translated("%ls on the same disk is marked %ls too.", "W2")
translated("It is on the same disk as %ls, which is marked as lost or broken.", "W2")

# ---- W4 ---------------------------------------------------------------------------------------------
setup = main[main.find("A whole drive is called what its own label says"):]
setup = setup[:setup.find("if (g_label_encrypt)")]
first_offer = setup.find("offer_maybe_erased(")
name_box = setup.find("MAKEINTRESOURCEW(IDD_LABEL)")
if first_offer < 0 or name_box < 0 or first_offer > name_box:
    bad("W4: the wiped question is not asked before the name")
off = body("offer_maybe_erased")
has(off, "tc.nDefaultButton = def;", "offer_maybe_erased", "W4")
has(off, "same_root8(o[i].last_root, root8)", "offer_maybe_erased", "W4")
has(off, "went with the wipe", "offer_maybe_erased", "W4")
lacks(off, "Mark the %lld copy on %ls missing?", "offer_maybe_erased", "W4")
lacks(main, 'T(L"Mark them missing")', "gui/main.c", "W4")
has(body("bad_now"), "ms->copies_wiped", "bad_now", "W4")
translated("Set this disk up again as %ls?", "W4")
translated("Set it up again", "W4")
translated("%lld old copy went with the wipe", "W4")
translated("Wiped", "W4")

# ---- W5 ---------------------------------------------------------------------------------------------
# (Unless files wait that only that drive can take: fix check 0.26.0, W5.)
has(body("left_out_why"), "disk_adds_nothing(d)", "left_out_why", "W5")
has(body("disk_adds_nothing"), "disk_counted_elsewhere(d)", "disk_adds_nothing", "W5")
has(main[main.find("/* Nor one on the disk of a drive set up before it"):][:400], "!disk_adds_nothing(d)",
    "the main button's choice", "W5")
translated("it is on the same disk as %ls, so a backup to it adds no copy that counts", "W5")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
