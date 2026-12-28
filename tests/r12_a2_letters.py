#!/usr/bin/env python3
"""A drive just plugged in is waited for until its letter can be read: Windows
says that it arrived a moment before, and may say nothing more. The window
only builds for Windows, so its function (await_letters, gui/main.c) is built
on its own here, with a made-up Windows whose letter comes late, stands for
nothing for a while, or goes again; and the drives job calls it before it
looks at any drive.

Run as  r12_a2_letters.py <source folder> <C compiler>"""
import os
import re
import subprocess
import sys
import tempfile

main = open(os.path.join(sys.argv[1], "gui", "main.c"), encoding="utf-8").read()
m = re.search(r"^static void await_letters\(DWORD arrived\)\n\{\n.*?^\}\n", main, re.S | re.M)
job = re.search(r"case JOB_DRIVES: \{\n(.*?)\n        break;", main, re.S)
if not m or not job or not 0 <= job.group(1).find("await_letters(j->arrived);") < job.group(1).find("bd_media_look_all("):
    print("FAIL: the drives job does not wait for the letters that arrived before it looks")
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
''' + (m.group(0) if m else "") + r'''
static int wrong;
static void go(const char *what, DWORD arrived, int letter, int volume, int gone, int least, int most)
{
    now = 0; letter_at = letter; volume_at = volume; gone_at = gone;
    await_letters(arrived);
    if (now < least || now > most) { printf("FAIL: %s: waited %d ms, not %d to %d\n", what, now, least, most); wrong++; }
}
int main(void)
{
    int never = 1 << 30;
    go("nothing arrived", 0, never, never, never, 0, 0);
    go("there at once", T, 0, 0, never, 0, 0);
    go("the letter comes late", T, 300, 300, never, 300, 400);
    go("the letter stands for nothing yet", T, 0, 700, never, 700, 800);
    go("another one there, this one late", T | 4u, 200, 400, never, 400, 500);
    go("gone again", T, 0, 500, 100, 1500, 2500);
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
