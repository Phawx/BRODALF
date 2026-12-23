#!/usr/bin/env python3
"""The window brings in what a drive's copy of the database knows, and names
files changed, renamed or deleted in two places: checked in the source.

Usage: r3_m4_gui.py <source folder>
"""
import os
import re
import sys

SRC = os.path.abspath(sys.argv[1]) if len(sys.argv) > 1 else os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
with open(os.path.join(SRC, "gui", "main.c"), encoding="utf-8") as f:
    main = f.read()
failures = []


def body(name):
    m = re.search(r"^[a-zA-Z][^\n;]*\b%s\([^;{]*\)\n\{\n(.*?)^\}" % name, main, re.M | re.S)
    if not m:
        failures.append("%s not found" % name)
        return ""
    return m.group(1)


def has(where, *what):
    t = body(where)
    for w in what:
        if w not in t:
            failures.append("%s lacks %s" % (where, w))


# Nothing sends the person from one database to the other any more.
if "recover from it instead" in main or "Recover from this drive" in main:
    failures.append("a drive that knows more is answered with a recovery")
# Offered as a drive is plugged in and after a scan that brought one in; a
# warning with the same button stays until it is in.
has("offer_drive_database", "Bring in what this drive knows", "take_in_from(", "g_not_taken")
has("after_drives", "offer_drive_database(")
has("after_scan", "not_taken_forget(j->take_from)", "offer_drive_databases()")
has("cut_warning", "WA_TAKE_IN")
# It is a job that scans after it, and no other scan takes its place.
has("take_in_from", "unlock_ui(", "new_job(JOB_SCAN)", "take_from")
has("enqueue", "!j->catch_up && !j->take_from")
has("worker", "take_in_all(", "bd_behind_beside(")
has("take_in_all", "bd_take_in(")
# Both versions of a file changed in two places can be had side by side.
has("ask_behind", "bd_list_behind", "BD_PARTED_BOTH", "BD_PARTED_RENAMED", "BD_PARTED_GONE", "Put the other version beside mine")
has("parted_warning", "WA_BEHIND")
if failures:
    print("\n".join(failures))
    sys.exit(1)
print("ok")
