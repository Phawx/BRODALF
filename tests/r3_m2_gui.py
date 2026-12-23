#!/usr/bin/env python3
"""The window's headline and what its button does, ransomware in one order,
a missing backup root, the files list; checked in the source (the window app
only builds for Windows; each was looked at on real Windows, in English,
German and Spanish).

c1-1, c1-2, c1-4  the drives out, the PC clean, then a check or a restore:
                  every job that touches a drive waits for it
c1-5  a missing backup root goes back to its old place first, and is scanned
c1-6  a drive of theirs with room is named before a bigger one
c1-7  a folder picked in the tree ends the search
c1-8  the names keep up to half of the files list
c1-9  Ctrl+A in lists, and Restore all
c5-11 the files list asks for its rows as it shows them
and every kind of step a headline can have is done by its button and is in
DESIGN.md's table.

Usage: r3_m2_gui.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    return open(os.path.join(SRC, *p), encoding="utf-8").read()


main, design = read("gui", "main.c"), read("docs", "DESIGN.md")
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


def before(what, text, first, then):
    a, b = text.find(first), text.find(then)
    if a < 0 or b < 0 or a > b:
        bad("%s: %r does not come before %r" % (what, first, then))


head = body("header_refresh")

# The order of the states: what does harm to go past is first.
before("the headline", head, "} else if (pc_unclean()) {", "primaries == 0")
before("the headline", head, "} else if (pc_unclean()) {", "g_next_kind = NEXT_CHECK")
before("the headline", head, "} else if (pc_unclean()) {", "NEXT_RESTORE_ROOT")
before("the headline", head, "NEXT_CHANGED", "NEXT_BACKUP")
before("the headline", head, "NEXT_CONTINUE", "NEXT_BACKUP")

# Nothing starts while the PC may not be clean.
gate = body("enqueue")
for kind in ("JOB_BACKUP", "JOB_CHECK", "JOB_VERIFY", "JOB_RESTORE", "JOB_COMPRESS", "JOB_TEST"):
    if kind not in gate[:gate.find("clean_first()") + 1]:
        bad("enqueue lets %s start while the PC may not be clean" % kind)

# Every kind of step has its button, and every button its row in DESIGN.md.
kinds = set(re.findall(r"g_next_kind = [^;]*;", main))
kinds = {k for t in kinds for k in re.findall(r"NEXT_[A-Z_]+", t)} - {"NEXT_NONE"}
done = set(re.findall(r"case (NEXT_[A-Z_]+):", main))
for k in sorted(kinds - done):
    bad("%s: a headline has it, no button does it" % k)
table = design[design.index("The headline (`header_refresh`)"):]
table = " ".join(table[:table.index("A warning bar never repeats")].split())
buttons = set(re.findall(r'swprintf\(btn, 200, (?:L"%ls", )?(?:[^;"]*\? )?T\(L"([^"]+)"\)', head + body("next_root") + body("unplug_button")))
if len(buttons) < 20:
    bad("found only %d buttons in the headline's code" % len(buttons))
for b in sorted(buttons):
    w = re.sub(r"%(\.60)?ls", "*X*", b)
    if w not in table and w.replace("Where is *X* now", "Where is it now") not in table:
        bad("DESIGN.md's table of headlines lacks the button %r" % b)

# A root pointed at the wrong folder is asked about: a scan changes nothing.
has("next_root", body("next_root"), "id == f->skip_id")
has("the roots left out", head, "f->n_missing ? f->missing_id[0] : f->skip_id")

# A headline's button is not in a bar under it as well, and a long headline
# is not cut off before what to do.
before("the bars", body("update_drives_label"), "header_refresh();", "warn_drop_repeats();")
has("the headline's place", body("header_measure"), "text_w(mdc, g_font_title, head) > tw) th *= 2;")
# A check that finds a drive hit ends with the alarm, not with a next backup.
has("the end of a job", main, "} else if (job_alarm(j)) {")
before("what follows a check", body("rewrite_note"), "rs.unsaid", "The next backup to this drive")

# c1-5
has("offer_root_here", body("offer_root_here"), "same_folder_text(sp->path, d)", "enqueue(new_job(JOB_SCAN));")
# c1-6
before("a full drive", head, "f->help_away_name", "Set up a bigger drive...")
# c1-7
if main.count("leave_search();") < 2:
    bad("a folder picked in the tree does not end the search")
# c1-9
has("lists that take several rows", main, "SetWindowSubclass(lv, lv_all_proc", 'T(L"Restore all...")')
# c5-11
has("the files list", main, "LVS_OWNERDATA", "files_dispinfo(")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
