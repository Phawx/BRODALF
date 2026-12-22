#!/usr/bin/env python3
"""The command line's side of findings 1, 3, 4, 5, 14 and 15 of the 0.21.0
critique:

- 1: an extra place whose starred files are over its size limit says so
  (places, preview, backup), never as up to date or "the drive is full".
- 3: turning on the database file's encryption lists the earlier plain
  copies on the drives and extra places; a passphrase change lists the
  copies that still unlock the encrypted copies with an earlier passphrase. Nothing is removed.
- 4: a backup to an extra place gives no "use a drive on another disk"
  warning, and over-limit files are a note, not failures or no room.
- 5: setting up an extra place says the database and the program go there
  too and count against the limit; the limit counts them.
- 14: drives, status and places say how many database copies there are and
  what they take.
- 15: drive setup asks nothing about where a drive is kept.

Run as  cli_critique_021c.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


def run(*args, env=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                       timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr")):
        for w in ([want] if isinstance(want, str) else (want or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def db_copies(folder):
    n = 0
    for top, dirs, files in os.walk(folder):
        n += sum(1 for f in files if f.startswith("catalog-r") and f.endswith(".brodalf"))
    return n


src = os.path.join(WORK, "src")
for i in range(3):
    write(os.path.join(src, "docs", "f%d.txt" % i), ("file %d " % i) * 400)
cat = os.path.join(WORK, "c.brodalf")
da, db, place = (os.path.join(WORK, n) for n in ("A", "B", "place"))
for d in (da, db, place):
    os.makedirs(d)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)

# 15: setting up a drive asks nothing, and says nothing about where it is kept.
o, e = expect(0, "15: set up A", "drive", cat, da, "Red", no_out=["kept", "location"], no_err=["kept in", "location"])
expect(0, "15: set up B", "drive", cat, db, "Blue")
expect(None, "back up A and B", "backup", cat, da, db)

# 14: what the database copies take, on drives and in status.
o, _ = expect(0, "14: drives", "drives", cat, out=["of the database (", "one more at each backup; none is ever removed"])
o, _ = expect(0, "14: status", "status", cat, "Red", out="of the database")
o, _ = expect(0, "14: drives --json", "drives", cat, "--json")
try:
    j = json.loads(o)
    if not any(d.get("database_copies", 0) >= 1 and d.get("database_copies_bytes", 0) > 0 for d in j):
        bad("14: drives --json has no database_copies\n" + o)
except ValueError:
    bad("14: drives --json is not JSON\n" + o)

# 5: an extra place with a small limit says what goes there besides the starred files.
# The limit is one BRODALF's own files (a copy of the database, with room for
# the next one) fill: since critique 0.25.0, 25, the program is not copied
# past it, so 100 KB no longer is.
o, e = expect(0, "5: an extra place", "place", cat, place, "Cloud folder on this PC", "--limit", "20KB",
              out=["a copy of the database there", "count against the limit", "--encrypt"], no_err="same disk")
expect(0, "star docs", "star", cat, "src", "docs")

# 1 and 5: places says the starred files are over the limit, and what BRODALF's own files take.
o, _ = expect(0, "1: places", "places", cat,
              out=["[3 over the limit]", "is BRODALF's own", "over the limit: 3 starred files",
                   "copy of the database"], no_out="up to date")
o, _ = expect(0, "1: places --json", "places", cat, "--json")
try:
    j = json.loads(o)
    p = j[0] if isinstance(j, list) else j
    if not (p.get("own_bytes", 0) > 0 and p.get("over_limit_files") == 3 and p.get("used_bytes", 0) >= p["own_bytes"]):
        bad("1: places --json: own_bytes, over_limit_files\n" + o)
except (ValueError, KeyError, IndexError):
    bad("1: places --json\n" + o)
expect(0, "1: preview", "preview", cat, "Cloud folder on this PC",
       out=["3 starred files", "limit you set", "so none go there"])

# 1 and 4: the backup to the place: a note, no problems, no other-disk warning.
o, e = expect(0, "4: backup to the place", "backup", cat, "Cloud folder on this PC",
              out=["nothing copied", "note: 3 starred files", "over the 20 KB limit you set for this place"],
              no_out=["drive is full", "nothing new since"], no_err=["same disk", "do not count as a backup", "problem"])
o, _ = expect(0, "4: backup to the place --json", "backup", cat, "Cloud folder on this PC", "--json")
try:
    j = json.loads(o)
    if not (j.get("files_over_limit") == 3 and j.get("files_no_room", 0) == 0 and j.get("files_failed", 0) == 0):
        bad("4: backup --json: files_over_limit\n" + o)
except ValueError:
    bad("4: backup --json\n" + o)

# The limit counts BRODALF's own files: raised to leave room for them, the files go.
expect(0, "5: raise the limit", "place-limit", cat, "Cloud folder on this PC", "none")
o, _ = expect(0, "5: backup with no limit", "backup", cat, "Cloud folder on this PC", out="3 copied")

# 3: turning on the database file's encryption lists the earlier plain copies.
before = {d: db_copies(d) for d in (da, db, place)}
expect(0, "3: a passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
o, e = expect(0, "3: encrypt-database on", "encrypt-database", cat, "on", env=P)
both = o + e
for want in ("Earlier copies of the database", "Red: ", "Blue: ", "Cloud folder on this PC (extra place): ",
             "Removing them is up to you; BRODALF leaves them be."):
    if want not in both:
        bad("3: encrypt-database lacks %r\n%s" % (want, both))
after = {d: db_copies(d) for d in (da, db, place)}
if after != before:
    bad("3: database copies changed: %r then %r" % (before, after))

# 3: after a passphrase change, the copies that open with the earlier one are listed, and kept.
expect(None, "back up A, encrypted copy", "backup", cat, da, env=P)
n_a = db_copies(da)
o, e = expect(0, "3: passphrase change", "passphrase", cat, "--drive", da,
              env={"BRODALF_PASSPHRASE": PASS, "BRODALF_NEW_PASSPHRASE": "another good one"})
both = o + e
for want in ("unlock your encrypted copies with an earlier passphrase", "Red: 1 copy", "Removing them is up to you"):
    if want not in both:
        bad("3: passphrase change lacks %r\n%s" % (want, both))
if db_copies(da) < n_a:
    bad("3: a database copy went missing from A")
expect(0, "3: drives says so", "drives", cat, env={"BRODALF_PASSPHRASE": "another good one"},
       out=["unlocks your encrypted copies with an earlier passphrase", "are not encrypted"])

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
