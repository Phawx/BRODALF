#!/usr/bin/env python3
"""Findings of the 0.26.0 critique, helper a: the window app's side. Each
block is named by the critique's number; the engine's side is checked by
tests/cli_fixes_026a.py.

1   a file no scan has read as it is now, and a folder the scan could not
    list, stay said until a scan reads them: in the verdict, the warnings,
    the tree and lists, Files at risk and a backup's end.
7   a backup root that was not found is never behind a green verdict.
9   a left-out file under a new name is said in the reader's language.
19, 60  a deleted file with no good copy left is not "never backed up", and
    a scan says which of the deleted files a restore cannot bring back.
25  files a stopped scan did not come to are not "could not be read".
26  Files at risk offers no new drive for files no drive can take.
61  nothing is offered to restore for a damaged file no drive holds.

Usage: gui_text_026a.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
with open(os.path.join(SRC, "gui", "main.c"), encoding="utf-8") as f:
    main = f.read()
failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


def body(name):
    m = re.search(r"^[a-z][^\n;=]*\b%s\([^;{]*\)\n\{\n(.*?)^\}" % name, main, re.M | re.S)
    if not m:
        bad("no function %s in gui/main.c" % name)
        return ""
    return m.group(1)


def has(where, name, what, *texts):
    for t in texts:
        if t not in where:
            bad("%s: %s does not have %r" % (what, name, t))


# ---- 1, 25 -------------------------------------------------------------------------
has(body("read_figures"), "read_figures", "1", "bd_safety_get(g_cat, 0, &safety)", "bd_folders_unread(")
v = body("header_refresh")
has(v, "the verdict", "1", "only_unread && f->us.files_unreadable > 0", "f->risk.files_at_risk == 0 && f->us.folders > 0",
    "could not be read, so it is not backed up as it is now", "waits for a scan to read it")
has(v, "the verdict", "25", "f->us.files_unreadable == 0 && f->us.files_not_yet > 0", "is not read yet, so it is not backed up")
has(v, "the verdict", "7", "f->us.roots_not_found + f->us.roots_held + f->us.roots_to_scan > 0")
i, j = v.find("f->us.folders > 0"), v.find("g_verdict_tone = here ? TONE_NEUTRAL : TONE_SAFE")
if not 0 <= i < j:
    bad("1: the verdict turns green before it asks for folders the scan could not list")
has(body("later_warnings"), "later_warnings", "1", "unread_warnings();")
has(body("unread_warnings"), "unread_warnings", "1", "f->us.folders", "WA_SCAN", "in_use_quiet()")
has(body("tree_chip"), "tree_chip", "1", "r->unread")
has(body("state_suffix"), "state_suffix", "1", "unread_note(n->unread)")
has(body("risk_file_cb"), "risk_file_cb", "1", "Changed since its last backup, and the scan could not read it. ")
has(body("say_not_read"), "say_not_read", "1", "us.files_not_yet", "us.folders")
has(body("not_read_cb"), "not_read_cb", "25", "BD_UNREAD_NOT_YET")
has(body("roots_unread_now"), "roots_unread_now", "1", "f->us.folders")

# ---- 9 -----------------------------------------------------------------------------
has(main, "the engine's messages", "9", '{"left out still under its new name: %p (the line %p left it out before; once',
    '{"%p was left out by the line %p under another name, so it is not backed up')

# ---- 19, 60, 61 ----------------------------------------------------------------------
has(body("worker"), "the scan's end", "19", "st.deleted_no_copy - st.deleted_no_good", "st.deleted_older_only", "st.deleted_lost_only")
has(body("deleted_cb"), "deleted_cb", "60", 'd->copies_bad) wcscpy(on, T(L"No good copy left"))')
has(body("gone_no_copy_cb"), "gone_no_copy_cb", "60", "d->copies_bad > 0")
has(body("restore_damaged"), "restore_damaged", "61", "f.copies == 0")

# ---- 26 ----------------------------------------------------------------------------
has(body("risk_fill"), "risk_fill", "26", "bd_risk_roots_away(", "un.files_unread + un.files_cloud", "if (no_drive) g_risk_add = 0;")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
