#!/usr/bin/env python3
"""The window app's state and words, by its source.

looks   the drives plugged in are looked at again after every job and when the
        window is activated; the headline is worked out again as the clock
        moves on.
old     every way to start a backup asks the same question about an old scan,
        and the headline and cards are not plain green over one.
times   one helper turns a time into local time, by the rules of its own day.
wiped   Files at risk, the plug-in question and the header know a wiped drive.
roots   a root that ransomware renamed is said so with the restore first, is
        named as not among the changed files, and the header's button opens
        the choices.

Run as  r1_e5_gui.py <source folder>
"""
import os
import re
import sys

main = open(os.path.join(sys.argv[1], "gui", "main.c"), encoding="utf-8").read()
flat = re.sub(r'"\s*\n\s*L?"', "", main)
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def func(name):
    m = re.search(r"^[a-z][^\n;]*\b%s\([^;{]*\)\n\{\n(.*?)^\}" % re.escape(name), main, re.S | re.M)
    if not m:
        bad("no function %s" % name)
        return ""
    return m.group(1)


def has(where, name, *codes):
    for c in codes:
        if c not in where:
            bad("%s lacks %r" % (name, c))


# ---- looks
if main.count("bd_media_look_all(") < 2:
    bad("the drives plugged in are not looked at again after a job and on activation")
has(main, "main.c", "ID_CLOCK_TIMER", "WM_TIMECHANGE", "clock_look(", "look_soon(")

# ---- old
has(func("backup_previewed"), "backup_previewed", "ask_scan_first(")
has(func("backup_all_previewed"), "backup_all_previewed", "ask_scan_first(")
has(main, "main.c", "f->risk.files_at_risk == 0 && scan_is_old(f->oldest_scan_ms)", "int64_t old_scan = j->kind == JOB_BACKUP ? bd_oldest_scan_ms(g_cat) : 0;")

# ---- times
for old in ("FileTimeToLocalFileTime", "localtime("):
    if old in re.sub(r"/\*.*?\*/", "", main, flags=re.S):
        bad("%s: a time of the other half of the year is an hour off" % old)

# ---- wiped
has(func("risk_fill"), "risk_fill", "wiped_here(d)", "g_risk_wiped")
has(func("cmd_risk"), "cmd_risk", "r == RISK_END_WIPED")
has(func("detail_where"), "detail_where", "wiped_here(d)")
if "is used. It is not one of your backup drives" in flat or "was plugged in. It is not one of your" in flat:
    bad("a disk that may be a wiped drive is still said not to be one of the backup drives")
has(func("offer_new_disk"), "offer_new_disk", "bd_media_renamed_folder(", "offer_erased_drive(")
has(func("after_damaged_id"), "after_damaged_id", "g_unread_id")
has(func("unread_id_warnings"), "unread_id_warnings", "WA_SET_UP_AT")

# ---- roots
place = func("relocate_source")
has(place, "relocate_source", "bd_root_replaced(sp->gone, sp->fresh)", "if (replaced && !no_copy) tc.nDefaultButton = PLACE_RESTORE;")
if place.find("if (replaced && !no_copy) { /* first") < 0 or place.find("if (replaced && !no_copy) { /* first") > place.find("PLACE_PICK;"):
    bad("the restore is not the first choice for a root that may have been hit by ransomware")
has(func("table_changed"), "table_changed", "held_not_in_words(")
has(func("restore_selection_as"), "restore_selection_as", "if (changed) held_not_in_words(held, 500);", "|| held[0]))")
has(main, "main.c", "case NEXT_ROOT: cmd_relocate_one(g_next_id); break;", "j->kind == JOB_RESTORE && j->held_root && !j->n_problems")

# ---- a copy's state, the check menu and a drive's name
if len(re.findall(r"\bcopy_state_words\(", main)) < 3:
    bad("the details and the versions list do not share the words for a copy's state")
has(func("drive_menu_cb"), "drive_menu_cb", "g->ms.copies_never_read > 0")
has(func("add_disk_at_ex"), "add_disk_at_ex", "free_drive_name(g_label_buf, 256);")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all good")
