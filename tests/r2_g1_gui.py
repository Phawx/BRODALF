#!/usr/bin/env python3
"""The window, the installer and README, checked in the source (the window
app only builds for Windows; each was looked at on real Windows, in
English, German and Spanish).

b1-2  what restores left alone is kept over the next restore
b1-3, b4-7  plain copies of what is set to be encrypted later are said with
      their drives, on their own and never folded
b1-4  several missing backup roots are named as several
b1-5  the note on a recovered database is made from how things stand
b1-6  a drive is not "up to date" while every backup root is away
b4-2  nothing is offered to restore when no drive has a copy
b4-4  README starts with Install and Your first backup; .brodalf files open
      in BRODALF, and the uninstaller takes that back
b4-5  README's pictures are there, and the screenshot tool makes them
b4-6  "Changed since backup" is the last word in the list to be cut
b4-8  a greyed Star it and Encrypt it... look greyed
b3-5  a database that could not be saved: why, as the save said it

Usage: r2_g1_gui.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    return open(os.path.join(SRC, *p), encoding="utf-8").read()


main, readme, nsi, shots = read("gui", "main.c"), read("README.md"), read("installer", "brodalf.nsi"), read("tools", "ui-screenshots", "Shots.cs")
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name):
    m = re.search(r"\n(?:static )?[\w \*]+\b%s\([^;{]*\)\s*\{" % re.escape(name), main)
    if not m:
        bad("no function %s" % name)
        return ""
    return main[m.start():main.index("\n}\n", m.end()) + 3]


def has(what, text, *wants):
    for w in wants:
        if w not in text:
            bad("%s: lacks %r" % (what, w))


# b1-2: only a restore of the same files into the same place, or the person, empties the list.
has("keep_conflicts", body("keep_conflicts"), "same_restore(c->by, j)", "all[n++] = *c;")
has("keep_restore", body("keep_restore"), "j->in_row", "keep_conflicts(j);")
if "g_conflicts = " in body("after_restore"):
    bad("after_restore replaces the files left alone")
if main.count("clear_conflicts();") != 2:
    bad("the files left alone are cleared somewhere else than by the person and with the database")

# b1-3, b4-7
has("show_detail's Encrypted row", main, 'bd_encrypt_plain_media_in(g_cat, r->source_id, mr, r->is_dir, plain_on_cb, &po);',
    'T(L"New copies only")')
if '[encrypted]")' in main:
    bad("a tooltip says [encrypted] of what is only set to be")
lay = body("layout_pages")
has("the Encryption tab's layout", lay, "pch = enc_plain_height(iw)", "list_few_rows(el)")
if "fold_height(pc" in lay:
    bad("the plain copies' warning folds")

# b1-4, b1-5, b1-6
has("the verdict", body("header_refresh"), "f->away_roots > 1", "that cannot be found (%ls): no drive can take them until then")
words = body("recovered_words")
has("recovered_words", words, "f->n_missing + f->n_waiting", "g_recovered_looked", "f->risk.files_at_risk > 0")
if "g_recovered_note" in main:
    bad("the note on a recovered database is written once and kept")
has("the Back up menu", main, "nothing to copy: %lld backup roots are left out until they are back (%ls free)",
    "!pv.last_scan_ms && !pv.roots_left_out")
if 'T(L"up to date (%ls free)")' in main:
    bad("a drive is up to date when nothing was scanned")

# b4-2
has("the question about a missing root", body("relocate_source"), "bd_source_restorable(g_cat, sp->id, &files, &held);",
    "if (!replaced && !no_copy && (!here || emptied || other))")
has("the red bar", body("update_drives_label"), "if (!no_copy) warn_button(w, 1, WA_RESTORE_ROOT")

# b4-6: the state keeps its words until the drives have given all they can.
cols = body("files_fit_cols")
if not 0 < cols.find("g_files_want_words)}") < cols.find("{FC_COPIES, S(72)}") < cols.find("{FC_STATUS, max(least_status, S(100))}"):
    bad("the Status column is cut before Copies on")

# b4-8
has("draw_toggle_button", body("draw_toggle_button"), "disabled ? gray", "|| disabled ? tc")

# b3-5
if "Another program may have held the database" in main:
    bad("one cause is given for every save that failed")
if main.count("not_saved_why") < 3:
    bad("a backup's end does not give the save's own reason")

# b4-4
order = [readme.find("\n## " + h + "\n") for h in ("Install", "Your first backup", "Status", "The Windows app", "Build")]
if -1 in order or order != sorted(order):
    bad("README does not start with Install and Your first backup, with Build further down: %s" % order)
part = nsi[:nsi.index('Section "Uninstall"')], nsi[nsi.index('Section "Uninstall"'):]
for key in ("Software\\Classes\\${FILE_TYPE}", "Software\\Classes\\.brodalf"):
    if 'WriteRegStr HKCU "%s' % key not in part[0]:
        bad("the installer does not write " + key)
    if not re.search(r'DeleteReg(Key|Value)( /ifempty)? HKCU "%s' % re.escape(key), part[1]):
        bad("the uninstaller leaves " + key)
if "HKLM" in nsi or "HKCR" in nsi:
    bad("the installer writes outside this user's keys")

# b4-5
used = set(re.findall(r"\]\(docs/images/([\w-]+\.png)\)", readme))
there = set(f for f in os.listdir(os.path.join(SRC, "docs", "images")) if f.endswith(".png"))
if used != there:
    bad("README's pictures and docs/images differ: %s" % sorted(used ^ there))
for f in used:
    if '"%s"' % f[:-4] not in shots:
        bad("the screenshot tool does not take " + f)

if failures:
    sys.exit("%d failed" % len(failures))
print("all checks passed")
