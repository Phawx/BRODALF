#!/usr/bin/env python3
"""The second fix round after 0.26.0, the window app's side (i1 to i10),
checked in the source; the window app itself is built and run under Wine.

i1  "Recover from this drive" with a damaged copy looks on every drive, and
    opens none older than the open database without asking.
i2  online-only cloud files wait for a scan: no drive is advised for them.
i3  restoring the changed files as they were promises no Continue.
i4  a deleted file whose only copies are on drives marked lost says so.
i5  a check says old damage once, copies that went with a wipe left out.
i6  a folder no scan could look into is said as that, everywhere.
i7  whether a starred file is in an extra place goes by the place, not by
    a name that may hold ", ".
i8  a file no scan could read is not told to be backed up.
i9  the passphrase is asked for once when the database is encrypted.
i10 what holds beside the headline is told after it, most serious first.
j   what the last look found: a wiped drive is not "up to date" on Next
    backup, the list of one drive says that Restore all brings back more,
    and what the window itself logs is said in the language shown.
Every new text has German and Spanish (in the .po files).

Usage: gui_text_026i.py <source folder>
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


# ---- i1 ---------------------------------------------------------------------------------------------
rec = body("recover_copy")
has(rec, "if (alone && rp.c[start].bad)", "recover_copy", "i1")
has(rec, "gather_revs(path, &rp); /* every drive's", "recover_copy", "i1")
lacks(rec, "bd_find_catalog_revisions(folder", "recover_copy", "i1")
ask = rec.find("!recover_other_ok(c, exact)")
if not 0 <= ask < rec.find("bd_catalog_recover(c->path, d8)"):
    bad("i1: recover_copy copies another drive's copy before it asks")
has(body("recover_other_ok"), "ask_recover_older(", "recover_other_ok", "i1")

# ---- i2 ---------------------------------------------------------------------------------------------
head = body("header_refresh")
has(head, "f->risk.files_at_risk <= f->risk.files_unread + f->risk.files_cloud", "header_refresh", "i2")
has(head, "only_unread && f->risk.files_cloud > 0", "header_refresh", "i2")
has(head, "f->away_files + f->waits_scan >= n", "header_refresh", "i2")
lacks(body("say_not_read"), "us.files_unreadable + us.files_cloud", "say_not_read", "i2")
translated("%lld file is online-only, so it is not backed up as it is now", "i2")
translated("It is in the cloud and not on this PC. Set it to Always keep on this device", "i2")

# ---- i3 ---------------------------------------------------------------------------------------------
sel = body("restore_selection_as")
has(sel, "if (p.any_offline && changed)", "restore_selection_as", "i3")
translated("\nBRODALF restores what the plugged-in drives hold now. For the files on another drive", "i3")
has(body("after_restore"), "undo_again_words()", "after_restore", "i3")

# ---- i4 ---------------------------------------------------------------------------------------------
dc = body("deleted_cb")
if not 0 <= dc.find("d->lost_drives[0]") < dc.find('T(L"No copy on any drive")'):
    bad("i4: the list says No copy on any drive before it names the lost drive")
has(body("gone_no_copy_cb"), "d->lost_drives[0]", "gone_no_copy_cb", "i4")
has(body("deleted_proc"), "only_lost++", "deleted_proc", "i4")
has(body("cmd_deleted"), "sum.files_retired += one.files_retired", "cmd_deleted", "i4")
translated("Only on %ls, marked lost or broken", "i4")

# ---- i5 ---------------------------------------------------------------------------------------------
job = main[main.find("    case JOB_VERIFY: {\n        bd_check_stats cs;"):]
job = job[:job.find("    case JOB_CHECK: {")]
lacks(job, "ms.copies_bad - cs.bad", "the end of a check", "i5")
if job.count("ms.copies_bad - ms.copies_wiped") != 1:
    bad("i5: old damage is not counted once, without the wiped copies")

# ---- i6 ---------------------------------------------------------------------------------------------
tip = body("card_tip")
lacks(tip, "else if (roots_unread_now())", "card_tip", "i6")
has(tip, "f->risk.roots_not_scanned > 0", "card_tip", "i6")
has(body("show_detail"), "folders_unseen_in(r)", "show_detail", "i6")
lines = main.split("\n")
for i, l in enumerate(lines):
    if "Nothing waits for a backup." in l and "!us.folders" not in lines[i - 1]:
        bad("i6: Next backup says nothing waits though a folder was not looked into")
translated("Not known: the last scan could not look into it.", "i6")

# ---- i7 ---------------------------------------------------------------------------------------------
has(body("star_places_cb"), "c->ids[i] == m->media_id", "star_places_cb", "i7")
lacks(body("star_places_cb"), "name_listed", "star_places_cb", "i7")

# ---- i8 ---------------------------------------------------------------------------------------------
has(body("show_detail"), 'skips ? skips : T(L"Back up to put a copy on a drive.")', "show_detail", "i8")
has(body("backup_skips_words"), "r->unread", "backup_skips_words", "i8")

# ---- i9 ---------------------------------------------------------------------------------------------
prev = body("backup_previewed")
if not 0 <= prev.find("backup_ask_db_key()") < prev.find("%lld file to back up is in a folder"):
    bad("i9: a backup to one drive offers to back up everything else first")
every = body("cmd_backup_all")
if not 0 <= every.find("if (!backup_ask_db_key()) return;") < every.find("BRODALF backs up what needs no passphrase"):
    bad("i9: a backup to every drive offers to back up the rest first")

# ---- i10 --------------------------------------------------------------------------------------------
also = body("verdict_also")
at = [also.find("(said & %s)" % k) for k in ("ALSO_WIPED", "ALSO_UNREAD", "ALSO_NOT_YET", "ALSO_CLOUD", "ALSO_NOT_SCANNED",
                                             "ALSO_ROOTS", "ALSO_FOLDERS", "ALSO_DOUBT")]
if -1 in at or at != sorted(at):
    bad("i10: verdict_also lacks one of them, or not the most serious first: %s" % at)
has(head, "verdict_also(f, said,", "header_refresh", "i10")
translated("Also: ", "i10")

# ---- j ----------------------------------------------------------------------------------------------
has(main, "sel_wiped = d->uncounted == 5 || d->hit;", "Next backup", "j")
if "if (wiped) {\n            } else if (o->held) {" not in main:
    bad("j: Next backup goes on about copies on a wiped drive")
has(body("table_changed"), "also brings back changed and deleted files that only your other drives hold", "table_changed", "j")
has(head, "no copy of its current version.", "header_refresh", "j")
pats = lang.core_patterns()["g_core_lines"]
logged = re.findall(r'snprintf\(line, sizeof\(line\), "(not backed up: [^"]*)"', main)
if len(logged) < 2:
    bad("j: the lines the window logs were not found")
for fmt in logged:
    if not any(lang.core_match(p, fmt.replace("%s", "x")) is not None for p, _ in pats):
        bad("j: no pattern in g_core_lines for %r" % fmt)
skip = read("src", "scan.c")
for line in re.findall(r'^    "# ([^"]*)\\n"', skip, re.M):
    if 'N_(L"%s")' % line not in main:
        bad("j: a comment of the first skip list stays English: %r" % line)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
