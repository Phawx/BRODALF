#!/usr/bin/env python3
"""Group f of the 0.25.0 critique fixes, the window app's side, checked in
the source (the window app is built and looked at under Wine). Each block
names the critique finding.

W5  the Next backup tab, for a drive on the same disk as a drive set up
    before it (or on your files' own disk), says so first, and when none of
    the files a backup would copy gains a copy that counts, says that
    instead of "The next backup to this drive copies N files", and greys
    its Back up button as it does for a drive where nothing fits. When only
    some gain one, it says how many.
Every new text has German and Spanish.

Usage: gui_text_025f.py <source folder>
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


# ---- W5 ---------------------------------------------------------------------------------------------
nxt = body("fill_next")
# The drive's disk is looked at when the Next backup tab is filled for it.
has(nxt, "disk_counted_elsewhere(d)", "fill_next", "W5")
has(nxt, "d->same_disk_all_roots", "fill_next", "W5")
has(nxt, "count_note(d, disk_buf", "fill_next", "W5")
has(nxt, 'wadd(&t, L"%ls ", disk_note)', "fill_next", "W5")
# How many of the files to copy would gain a copy that counts.
has(nxt, "fig->fit.files_short", "fill_next", "W5")
has(nxt, "bd_backup_fit(g_cat, g_next_media, &pv, &fi)", "fill_next", "W5")
has(nxt, "g_next_opts[sel].adds_nothing = adds_nothing;", "fill_next", "W5")
# "copies N files" is not said when none gains a copy.
copies_at = nxt.find('L"The next backup to this drive copies %lld file (%ls)')
none_at = nxt.find('L"A backup to it would copy %lld file (%ls), but it would gain no copy')
if copies_at < 0 or none_at < 0 or none_at > copies_at:
    bad("W5: fill_next does not say, before the usual count, that the backup would gain no copy")
elif "else if (adds_nothing)" not in nxt[:none_at][-400:]:
    bad("W5: the no-copy words are not chosen by adds_nothing")
has(nxt, "if (gains > 0 && gains < pv.files_to_copy)", "fill_next", "W5")
# Nothing later in the text speaks as if the backup were useful.
has(nxt, "!pv.nothing_fits && !adds_nothing)", "fill_next", "W5")
has(nxt, "if (pv.nothing_fits || o->held || adds_nothing) {", "fill_next", "W5")
# The button greys as for a drive where nothing fits.
if not re.search(r"EnableWindow\(CTL\(ID_NEXT_BACKUP\),[^;]*!o->nothing_fits && !o->adds_nothing\)", main):
    bad("W5: the Next backup button is not greyed for a drive where nothing gains a copy")
has(main, "held, nothing_fits, adds_nothing; } media_row;", "media_row", "W5")
translated("A backup to it would copy %lld file (%ls), but it would gain no copy and no place that counts.", "W5")
translated(" Of them, only %lld gains a copy that counts", "W5")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
