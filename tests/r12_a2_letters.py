#!/usr/bin/env python3
"""A drive just plugged in is looked for while Windows gives it its letter: the
letter may be gone again for a moment after Windows said that it arrived, and
no second word need come. The window only builds for Windows, so its function
(letter_type, gui/main.c) is built on its own here, with a made-up Windows
whose letter comes late, stands for nothing for a while, or goes for good; and
the look at the drives asks it for each letter as that letter's turn comes.

Run as  r12_a2_letters.py <source folder> <C compiler>"""
import os
import re
import subprocess
import sys
import tempfile

main = open(os.path.join(sys.argv[1], "gui", "main.c"), encoding="utf-8").read()
m = re.search(r"^static UINT letter_type\(int letter, int arrived\)\n\{\n.*?^\}\n", main, re.S | re.M)
look = re.search(r"^static void run_drives\(job \*j\)\n\{\n(.*?)^\}\n", main, re.S | re.M)
if not m or not look or "letter_type(i, arrived)" not in look.group(1) or "GetLogicalDrives" in look.group(1):
    print("FAIL: the look at the drives does not wait for a letter that arrived when its turn comes")
    sys.exit(1)

PROGRAM = r'''
#include <stdio.h>
#include <wchar.h>
typedef unsigned DWORD; typedef unsigned UINT;
enum { DRIVE_UNKNOWN, DRIVE_NO_ROOT_DIR, DRIVE_REMOVABLE, DRIVE_FIXED };
static int now, letter_at, volume_at, gone_at; /* ms */
#define T (1u << 19)
static DWORD GetLogicalDrives(void) { return 4u | (now >= letter_at && now < gone_at ? T : 0); }
static UINT GetDriveTypeW(const wchar_t *r) { return r[0] != L'T' ? DRIVE_FIXED : now >= volume_at && now < gone_at ? DRIVE_REMOVABLE : DRIVE_NO_ROOT_DIR; }
static void Sleep(int ms) { now += ms; }
''' + m.group(0) + r'''
static int wrong;
static void go(const char *what, int letter, int arrived, int from, int volume, int gone, UINT want, int least, int most)
{
    now = 0; letter_at = from; volume_at = volume; gone_at = gone;
    UINT type = letter_type(letter, arrived);
    if (type != want || now < least || now > most) { printf("FAIL: %s: %u after %d ms, not %u after %d to %d\n", what, type, now, want, least, most); wrong++; }
}
int main(void)
{
    int never = 1 << 30;
    go("no disk there", 19, 0, never, never, never, DRIVE_NO_ROOT_DIR, 0, 0);
    go("not one that arrived", 19, 0, 300, 300, never, DRIVE_NO_ROOT_DIR, 0, 0);
    go("there at once", 19, 1, 0, 0, never, DRIVE_REMOVABLE, 0, 0);
    go("another one", 2, 1, never, never, never, DRIVE_FIXED, 0, 0);
    go("gone for a moment", 19, 1, 300, 300, never, DRIVE_REMOVABLE, 300, 400);
    go("the letter stands for nothing yet", 19, 1, 0, 700, never, DRIVE_REMOVABLE, 700, 800);
    go("gone for good", 19, 1, 0, 500, 100, DRIVE_NO_ROOT_DIR, 1500, 2500);
    return wrong;
}
'''
with tempfile.TemporaryDirectory() as d:
    c = os.path.join(d, "t.c")
    with open(c, "w") as f:
        f.write(PROGRAM)
    r = subprocess.run([sys.argv[2], "-o", os.path.join(d, "t"), c], capture_output=True, text=True)
    r = r if r.returncode else subprocess.run([os.path.join(d, "t")], capture_output=True, text=True)
    print(r.stdout + r.stderr, end="")
    sys.exit(1 if r.returncode else 0)
