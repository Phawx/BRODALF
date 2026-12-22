#!/usr/bin/env python3
"""Helper l5 of the 0.25.0 critique's Low findings, the command line's side:
the recovery sheet shows an extra place's size limit, not its whole disk
(W27; the sheet's sizes in the window's language are in gui_text_025l5.py).

Run as  cli_fixes_025l5.py <brodalf-cli> <empty work folder> [W27 ...]
(POSIX only). With finding numbers, only those blocks run.
"""
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(a.upper() for a in sys.argv[3:] if not a.startswith("--"))
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def want(u):
    return not ONLY or u in ONLY


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])


def run(*args):
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=ENV, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args):
    rc, o, e = run(*args)
    if rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    return o + e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


# ---- W27: an extra place with a size limit is listed on the recovery
# sheet at its limit, with the room left under it; its disk's size is not
# given as the place's size.
if want("W27"):
    base = os.path.join(WORK, "w27")
    src = os.path.join(base, "R")
    write(os.path.join(src, "a.txt"), "a" * 1000)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "W27: new", "new", cat, src)
    expect(0, "W27: scan", "scan", cat)
    expect(0, "W27: star", "star", cat, "R", "a.txt")
    place = os.path.join(base, "Extra")
    os.makedirs(place)
    expect(0, "W27: place", "place", cat, place, "extra folder on this computer", "--limit", "50MB")
    expect(0, "W27: backup", "backup", cat, "extra folder on this computer")
    sheet = os.path.join(base, "sheet.html")
    expect(0, "W27: sheet", "sheet", cat, sheet)
    with open(sheet, encoding="utf-8") as f:
        t = f.read()
    row = t[t.find("extra folder on this computer"):]
    row = row[:row.find("</tr>")]
    if "50 MB" not in row or "the size limit you set" not in row:
        bad("W27: the extra place's row does not give its 50 MB limit\n" + row)
    if "left under the limit" not in row:
        bad("W27: the extra place's row does not give the room left under its limit\n" + row)


if failures:
    print("\n%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
