#!/usr/bin/env python3
"""Low findings of the 0.25.0 critique, helper l1: the window app's side.
Each block is named by the critique's number.

37  a drive set up again as wiped shows no backup from before the wipe
    (the engine's last backup starts at the wipe), and its details say
    "not backed up to since it was set up again as wiped", not "never
    backed up to", in German and Spanish too.
53  a job cut short beside a backup is not counted as "1 more drive": the
    count is of backups only, a copy of the database cut short on the same
    drive adds its own step, and any other job is told in the log.

Usage: gui_text_025l1.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def read(*p):
    with open(os.path.join(SRC, *p), encoding="utf-8") as f:
        return f.read()


failures = []


def bad(what):
    failures.append(what)
    print("FAIL: " + what)


main = read("gui", "main.c")
status = read("src", "status.c")


def po_has(lang, msgid):
    # Read with the project's own .po reader: a long translation may be
    # wrapped over several lines (tools/lang.py update does that).
    sys.path.insert(0, os.path.join(SRC, "tools"))
    import lang as po
    return any(e.msgid == msgid and not e.obsolete and any(e.msgstr.values())
               for e in po.read_po(os.path.join(SRC, "gui", "lang", lang + ".po")))


# ---- 37 ----------------------------------------------------------------------------
# By the order of the jobs: the PC's clock may have been wrong for one.
if "kind='backup' AND media_id=?1 AND id>COALESCE((SELECT MAX(id) FROM jobs WHERE media_id=?1 AND kind='wiped'),0)" not in status:
    bad("37: the last backup is not taken from after the drive was set up again as wiped (src/status.c)")
for s in ("%ls    Not backed up to since it was set up again as wiped (%ls)\r\n",
          "None since it was set up again as wiped (%ls)"):
    if 'T(L"%s")' % s.replace("\r", "\\r").replace("\n", "\\n") not in main:
        bad("37: the window app lacks %r" % s)
    for lang in ("de", "es"):
        if not po_has(lang, s):
            bad("37: %s.po lacks %r" % (lang, s))
i = main.find("Not backed up to since it was set up again as wiped")
if i < 0 or "ms.wiped_ms" not in main[i - 400:i]:
    bad("37: the wiped wording is not chosen by the drive's wiped_ms")

# ---- 53 ----------------------------------------------------------------------------
cc = main[main.index("static void cut_check(void)"):]
cc = cc[:cc.index("\n}\n")]
if "bd_catalog_job_cut_at" not in cc:
    bad("53: cut_check does not look at each job cut short")
if "g_cut.count = c.count" in cc:
    bad("53: every job cut short is still counted as a drive of the backup")
if "db_copy_too" not in cc or "log_append" not in cc:
    bad("53: a database copy cut short beside the backup, or another job, is not told")
cw = main[main.index("static void cut_words("):]
cw = cw[:cw.index("\n}\n")]
if "g_cut.db_copy_too" not in cw:
    bad("53: the backup's warning does not add the database copy's step")
if "int bd_catalog_job_cut_at(" not in read("include", "brodalf.h"):
    bad("53: the engine gives no way to read each job cut short")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
