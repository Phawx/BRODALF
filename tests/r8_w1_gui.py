#!/usr/bin/env python3
"""The window app, by its source: nothing is backed up, or called green, from a
scan nobody has repeated since the person worked on.

scan    every backup the person starts goes through scan_then: no job of kind
        JOB_BACKUP is queued past it, but for one that follows a scan of its
        own, tries again what just ran, or was asked about after that scan.
look    changes are looked for when the window comes to the front and when a
        drive is plugged in, not while anything else runs, and what the person
        presses ends it.
as of   the green headline, the cards and the end of a backup say as of when.

Run as  r8_w1_gui.py <source folder>
"""
import os
import re
import sys

main = open(os.path.join(sys.argv[1], "gui", "main.c"), encoding="utf-8").read()
code = re.sub(r"/\*.*?\*/", "", main, flags=re.S)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


FUNCS = {m.group(1): m.group(2) for m in re.finditer(r"^[a-z][^\n;]*?\b(\w+)\([^;{]*\)\n\{\n(.*?)^\}", code, re.S | re.M)}


def has(name, *codes):
    if name not in FUNCS:
        bad("no function %s" % name)
        return
    for c in codes:
        if c not in FUNCS[name]:
            bad("%s lacks %r" % (name, c))


# ---- scan
ALLOWED = {  # makes a backup job and queues it itself: why
    "after_shadow",          # its scan of the files in use is queued just before it
    "backup_all_previewed",  # what it copies was read after the scan (cmd_backup_all)
    "main_proc",             # the job that just ended, again with the passphrase
}
for name, body in FUNCS.items():
    if "new_job(JOB_BACKUP)" not in body or name in ALLOWED:
        continue
    if not re.search(r"\b(start_backup|scan_then)\(", body):
        bad("%s starts a backup without a scan" % name)
    for v in re.findall(r"job \*(\w+) = new_job\(JOB_BACKUP\)", body):
        for m in re.finditer(r"(.*\n)?.*\benqueue\(%s\);" % v, body):
            if "else enqueue(%s);" % v not in m.group(0):  # add_disk_at_ex: a drive test, no backup
                bad("%s queues a backup without a scan" % name)
has("cmd_backup_all", "scan_then(p);", "start_backup(j);")
has("start_backup", "scan_then(b)", "backup_preview_later(b, 1,")
has("backup_preview_later", "if (scan) scan_then(p);")
has("id_missing_choice", "scan_then(j);")
has("scan_then", "scan_is_fresh()", "s->after = next;")
has("scan_is_fresh", "!g_left_app", "g_scan_took > SCAN_QUICK_MS", "SCAN_FRESH_MS")
has("after_scan", "run_after(j);")
has("run_after", "changes_ok = 0;")
has("stop_job", "job_free(q);")
has("job_free", "job_free(j->after);")
has("enqueue", "*end = j->after;")
if "Scan your backup roots first?" in main:
    bad("a backup still asks whether to scan first")

# ---- look
has("look_try", "g_busy || g_ui_depth || g_queue", "GetLastInputInfo", "g_scan_took <= SCAN_QUICK_MS", "g_look_next")
has("main_proc", "look_soon_again(0);", "look_soon_again(1);", "look_yield();", "look_done(j);")
has("enqueue", "look_stop();")
has("end_session", "look_stop();")
if "if (g_look_on && look_input(&m)) look_yield();" not in code:
    bad("what the person presses does not end a look for changes")
if "set_busy(" in FUNCS.get("look_try", ""):
    bad("a look for changes turns the window's buttons off")

# ---- as of
if not re.search(r"#define SCAN_OLD_MS \(3600 \* 1000LL\)", code):
    bad("green lasts longer than an hour after a scan")
for m in re.finditer(r'"Every file has %d cop[^"]*"', code):
    if "as of the scan %ls" not in m.group(0):
        bad("a green headline does not say as of when: " + m.group(0))
has("card_state", "up_to_date_chip(c);")
has("worker", "j->no_scan || bd_is_old(as_of, SCAN_SAID_MS)", "This is as of the scan %ls")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all good")
