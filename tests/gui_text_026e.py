#!/usr/bin/env python3
"""Helper e of the 0.26.0 critique: the window app. The window only builds
for Windows, so these checks read its source; each was also looked at under
Wine. Each block is named by the critique's finding number.

Usage: gui_text_026e.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


main = read("gui", "main.c")
# String literals split over lines are put together, so a text is found whole.
flat = re.sub(r'"\s*\n\s*L"', "", main)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name, src=None):
    """The source of a function (its definition, not a declaration)."""
    for m in re.finditer(r"(?m)^[A-Za-z_][^\n;=]*\b%s\([^;{]*\)\s*\n\{" % re.escape(name), src or flat):
        end = (src or flat).find("\n}\n", m.end())
        return (src or flat)[m.start():end]
    bad("no function %s in gui/main.c" % name)
    return ""


def says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") not in flat:
            bad("%s: the window does not say %r" % (tag, t))


def not_says(tag, *texts):
    for t in texts:
        if t.replace('"', '\\"').replace("\n", "\\n") in flat:
            bad("%s: the window still says %r" % (tag, t))


# 15: plain copies of every version, and on lost drives, are named.
says("15", "Plain copies of earlier versions and of deleted files are counted too.")
if "lost_why" not in body("plain_on_cb"):
    bad("15: the drives with plain copies do not say which are marked lost")

# 16: a lost drive's copies of the database are named too.
if re.search(r"if \(m->lost_ms\) return 0;", body("earlier_cb")):
    bad("16: a lost drive is left out of those an earlier passphrase opens")

# 17: the bars take each drive's own unread copies from the engine.
hp = body("header_bar_pieces")
if "sd->files_unread" not in hp or "weight" in hp:
    bad("17: the bars do not show each drive's own copies not read back")
says("17", "Not read back yet on: %ls.")

# 67: the file list on a drive or in an extra place asks too.
if "bd_key_sheet_risk" not in body("cmd_export"):
    bad("67: Export asks only about a backup root")

# 78: every plugged-in drive counts only what fits.
if "to_copy += g->fit.files_fit" not in body("drive_menu_cb"):
    bad("78: the Back up menu's total counts files that do not fit")

# 80: a drive with more free than is kept is not said to have less.
hr = body("header_refresh")
if "no_file_fits" not in hr:
    bad("80: the verdict has one sentence for no room and for too little room")
says("80", "Nothing fits on %ls: past the space BRODALF keeps free on each drive for its database copies, the room left is too "
           "little for any of the files. Set up a bigger drive.")

# 81: of two drives on one letter, the one that is the whole drive is named.
if "strlen(d->root) <= 3" not in body("add_disk"):
    bad("81: the set-up menu names the first drive on a letter, not the one set up on it")

# 82: which drives were left out, first in the line and each in the log.
if "log_append" not in body("left_out_line") or body("cmd_backup_all").count("left_out_line(") < 3:
    bad("82: a drive left out of a backup to every drive is not named in the log")
not_says("82", "%d drive is left out of this backup: it failed the drive test, or its test data waits to be read back.")
if not re.search(r"Left out: %ls.*?j->many_left\);\s*\n\s*swprintf\(g_jp_line, SUMMARY_LEN \+ 400, L\"%ls %ls\", out", body("jp_result"), re.S):
    bad("82: the drives left out come last in the end card's line, where it is cut")

# 83: a folder in a backup root is refused before anything is asked.
ad = body("add_disk_at_ex")
if ad.find("bd_drive_root_check") < 0 or ad.find("bd_drive_root_check") > ad.find("same_volume_ok"):
    bad("83: a folder in a backup root is refused only after the questions")

# 86 and W22: the end of a backup names the drive; one that had everything
# says so, for every drive and extra place.
says("86", "Backup to %ls done: %lld file copied (%ls), %ls.", " %ls has no room for %lld file (%ls), which waits for another drive.")
not_says("86", " The drive is full: %lld file (%ls) did not fit and waits for another drive.")
if "was_up_to_date" not in body("run_backup_many"):
    bad("W22: a backup to every drive says 0 files copied, 0 already there of one that had everything")

# 87: where a drive is kept is only a note.
not_says("87", "kept somewhere else.")

# 88: Status of every drive names nothing fits and a shared disk.
dp = body("drive_problems")
if "nothing_fits" not in dp or "same_disk[0]" not in dp:
    bad("88: Status of every drive leaves out that nothing fits, or that two drives share a disk")

# 89: a drive whose figures are not read yet is not "Never" checked.
if not re.search(r"if \(!g\) \{[^}]*being read", body("local_view_fill")):
    bad("89: Last checked says Never while the figures are read")

# 90: no "Plug in X to back up to it" where nothing fits.
if not re.search(r"!g_next_opts\[sel\]\.nothing_fits\)[^;]*Plug in %ls to back up to it", flat, re.S):
    bad("90: Next backup says to plug in a drive where nothing fits")

# 91: a star is a setting; whether the file is there is said apart.
says("91", "Goes to your extra places.", "You have no extra place yet.", "It is not there yet.")
not_says("91", "Also backed up to your extra places", "With its folder: also backed up to your extra places")

# 94: the files short without the drive, not the largest drop of one bar.
ml = body("mark_lost_ui")
if "files_short" not in ml or "files_none" not in ml or "fa - fz > again" in ml:
    bad("94: the mark-lost question counts one full copy's drop, and not the files left with no copy")

# 97: one thing is "it".
says("97", " The next backup to this drive writes it again.", "Back up to %ls now to repair it",
     "Not plugged in now: %ls. It gets the new recovery key at its next backup.")

# 109: the first drive, while its first backup runs.
if "JOB_BACKUP" not in body("local_detail"):
    bad("109: Local backups says there are no drives while the first is being set up")

# W10, W25 of 0.25.0, and the deleted files whose copies went with a drive.
says("W10", "Nothing fits, same disk as %ls")
if "jp_title_h(pw)" not in body("jobpanel_paint"):
    bad("W25: a long end headline is cut at the smallest window size")
says("gone", "None of your drives has a copy of it, so it cannot be brought back. You can keep tracking it, or forget it.")
if "gone_no_copy" not in body("read_figures"):
    bad("gone: the deleted-files bar counts copies as they were at the scan")

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all e window-app checks passed")
