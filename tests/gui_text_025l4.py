#!/usr/bin/env python3
"""Helper l4 of the fixes for the 0.25.0 critique: the window app's states
and counts (W7-W10, W12-W19, W22), checked in the source (the window app is
checked under Wine and on Windows separately). The engine's side is in
test_gui_counts_025l4.c (W7, W8) and cli_fixes_025l4.py (W12).
Usage: gui_text_025l4.py <source folder>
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


def c_text(s):
    """s as it is written in a C wide string, folded the way the source
    folds long strings across lines ("...", then L"...")."""
    return s


def has_text(code, s):
    """code holds the wide string s, perhaps folded over several lines."""
    flat = re.sub(r'"\s*\n\s*L"', "", code)
    return s in flat


def po_has(tag, lang, msgid):
    """The .po for lang translates msgid (not left empty)."""
    po = read("gui", "lang", lang + ".po")
    e = msgid.replace("\\", "\\\\").replace('"', '\\"')
    flat = re.sub(r'"\n"', "", po)
    m = re.search(r'msgid "%s"\n(?:msgid_plural "[^\n]*"\n)?msgstr(?:\[0\])? "([^"\n]|\\")+' % re.escape(e), flat)
    if not m:
        bad("%s: %s.po does not translate %r" % (tag, lang, msgid))


def translated(tag, *msgids):
    for msgid in msgids:
        if not has_text(main, msgid):
            bad("%s: the window app does not say %r" % (tag, msgid))
        for lang in ("de", "es"):
            po_has(tag, lang, msgid)


header = body("header_refresh")
fill_next = body("fill_next")

# W7: files whose older versions are on drives have no copy of their
# current version, not "no copy yet"; a drive where nothing fits is too
# small, not full, and only files still short of copies wait for another
# drive.
if "files_older_only" not in header:
    bad("W7: the verdict does not tell files with an older version on a drive from files with no copy at all")
translated("W7", "%ls files have no copy of their current version yet",
           ", and %lld of them have no copy of their current version")
if "files_older_only" not in fill_next:
    bad("W7: Next backup says \"no copy anywhere\" for files whose older versions are on drives")
ab = body("after_backup")
if "nothing_fit" not in ab or not has_text(ab, "%ls is too small: nothing fits on it past the space BRODALF keeps free on each drive."):
    bad("W7: the end of a backup calls a drive where nothing fits \"full\"")
if "short_after" not in ab.split("TN(", 1)[-1] and "waits_short" not in ab:
    bad("W7: the end of a backup says every file that did not fit waits for another drive, not only those still short")
translated("W7", "%ls is too small: nothing fits on it past the space BRODALF keeps free on each drive.",
           " %lld files still short of the copies you want wait for another drive.",
           "Nothing fits on this drive: %ls Of the %lld files to copy, %lld still short of the copies you want wait for another drive; "
           "the others already have them.")

# W8: a folder's "N of M on a plugged-in drive" says how many of the N are
# only older versions.
translated("W8", "%ls of %ls on a plugged-in drive (%ls of them only as older versions)")
for fn in ("item_text", "tree_chip"):
    if "files_older_only" not in body(fn):
        bad("W8: %s counts files with only an older version as on a plugged-in drive, and does not say so" % fn)

# W9: while a drive's test data waits to be read back, the verdict's main
# button reads it back, not "Set up a bigger drive...".
m = header.find("Read back the test data")
fid = header.find("if (full_id && f->n_help_away == 0)")
if m < 0 or fid < 0 or m > fid:
    bad("W9: a drive test waiting to be read back does not come before \"Set up a bigger drive...\" in the verdict")
translated("W9", "Read back the test data",
           "The test data on %ls waits to be read back. Read it back to finish the drive test; then the drive can be backed up to.")

# W10: a drive where nothing fits that is also on the disk of another drive
# says both.
cs = body("card_state")
nf = cs.find('T(L"Nothing fits")', cs.find("g->pv.nothing_fits"))
if nf < 0 or "disk_counted_elsewhere(d)" not in cs[cs.find("g->pv.nothing_fits"):nf + 200]:
    bad("W10: a drive's card hides that it is on the same disk as another drive when nothing fits on it")
lv = body("local_view_fill")
if "c.same_disk" not in lv or "Same disk as %ls" not in lv:
    bad("W10: a drive's row in Local backups does not say it is on the same disk as another drive under another state")
translated("W10", "Same disk as %ls. Plugged in at %ls")

# W12: Local backups' main button for a drive where nothing fits is not
# Back up to it, and backing up to it is greyed (as in Next backup).
if not re.search(r"c\.no_room[^;]*\)\s*v->main_btn = LOCAL_MAIN_SETUP", lv) and "nothing_fits" not in lv:
    bad("W12: Back up to it stays the main button on a drive where nothing fits")
bs = body("update_buttons") if re.search(r"\bupdate_buttons\(", main) else main
if not re.search(r"local_btn_role\(ID_LOCAL_BACKUP\)\)[^;]*nothing_fits", main):
    bad("W12: Back up to it is not greyed for a drive where nothing fits")

# W13: a backup whose only problems are files that did not fit says that,
# not "finished with 43 problems", and What went wrong lists it.
jh = body("job_headline")
if "room_problems" not in jh:
    bad("W13: the backup's headline counts files still short of copies as problems")
translated("W13", "Backup finished: %lld files did not fit and still lack the copies you want.",
           "%lld files did not fit and still lack the copies you want: they wait for another drive.")
if main.count("j->room_problems") < 3:
    bad("W13: the files that did not fit are not kept apart from the other problems")

# W14: the size-limit dialog shows a limit below 1 GB in MB, keeps the limit
# when the text is not changed, and the card says when a place is over it.
pp = body("place_proc")
if "g_place_limit_text" not in pp or "1048576" not in pp:
    bad("W14: the size-limit dialog rounds a small limit to 0.01 GB and saves the rounded value")
if not has_text(cs, "Over its limit"):
    bad("W14: an extra place over its size limit is called Up to date")
translated("W14", "Over its limit")

# W15: Export CSV into a backup root while encryption is in use warns; the
# encryption notes say the log on this PC still names files.
ex = body("cmd_export")
if "dir_in_root" not in ex:
    bad("W15: Export CSV saves into a backup root with no warning")
translated("W15", "Save the file list inside a backup root?",
           "BRODALF's log on this PC still names your files in plain text: encrypting the database file does not change the log.")

# W16: Forget does not promise copies that are not there.
translated("W16", "Forget %d deleted file?\n\nIt was never backed up, so there is no copy of it. BRODALF stops tracking it. This "
                  "cannot be undone.")
if "backed_up" not in body("deleted_cb"):
    bad("W16: the deleted files list does not keep which files have copies")

# W17: the full-copy bars count what is not read back as the engine (and
# the command line) do: read-back copies first.
hp = body("header_bar_pieces")
if "b->files_read_back = rb" in hp:
    bad("W17: the window puts the copies not read back on other full copies than the command line")

# W18: the end of a restore beside a file names the file it wrote.
jl = body("job_log")
if "beside_as" not in jl:
    bad("W18: the restore's summary names the planned beside-name, not the one written")
translated("W18", " It was restored beside another file already there, as \"%ls\".")

# W19: the versions list shows each version's own modified time.
if not re.search(r'T\(L"Version"\), T\(L"Modified"\)', main):
    bad("W19: the versions list has no Modified column for each version")
if "c->mtime_ns" not in body("add_copy_row"):
    bad("W19: the versions list does not show the version's own modified time")

# W22: a backup with nothing to copy says the drive was already up to date.
translated("W22", "Backup done: the drive was already up to date, so nothing needed copying.")

if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all l4 window-app checks passed")
