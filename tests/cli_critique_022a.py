#!/usr/bin/env python3
"""The command line's side of findings 5, 7, 8, 9, 14, 21, 24, 28 and 29 of
the 0.22.0 critique:

- 5: drive setup on a folder that already is that drive says there is
  nothing to do, and never suggests or asks --wiped; --wiped is offered only
  for a folder with no drive ID file.
- 7: a drive with no room takes in whole copies it holds that the database
  does not know (left by a backup whose save never came), instead of
  saying they do not fit.
- 8: words after what a command takes are refused (exit 1), nothing done.
- 9: the extra place's forecast takes the files in the backup's order.
- 14: turning on the database file's encryption says scripts need
  BRODALF_PASSPHRASE.
- 21: command hints that can be pasted: the cut-short hint names the
  drive, swapped arguments are said, "nothing fits" suggests no bigger
  reserve.
- 24: a wrong passphrase is JSON kind "wrong_passphrase".
- 28: a drive inside a backup root, holding one, or being one is refused;
  drive-lost on an extra place does not speak of copies fewer.
- 29: --shadow-copy says it works only on Windows; a RAM disk drive is
  warned about.

Run as  cli_critique_022a.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import glob
import json
import os
import re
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
        for w in ([want] if isinstance(want, (str, re.Pattern)) else (want or [])):
            if (w.search(got) is None) if isinstance(w, re.Pattern) else w not in got:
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


def write_bytes(path, n, seed):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write((("%d-" % seed) * (n // 2 + 8)).encode()[:n])


def as_json(o, what):
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s" % (what, o))
        return {}


def fs_type(path):
    p = subprocess.run(["stat", "-f", "-c", "%T", path], capture_output=True, text=True)
    return p.stdout.strip() if p.returncode == 0 else ""


src = os.path.join(WORK, "src")
for i in range(4):
    write(os.path.join(src, "Docs", "f%d.txt" % i), ("file %d " % i) * 300)
cat = os.path.join(WORK, "c.brodalf")
blue = os.path.join(WORK, "blue")
green = os.path.join(WORK, "green")
for d in (blue, green):
    os.makedirs(d)
expect(0, "new", "new", cat, src)
expect(0, "scan", "scan", cat)
expect(0, "set up Blue WD", "drive", cat, blue, "Blue WD")
expect(None, "back up to Blue WD", "backup", cat, "Blue WD")

# 8: extra words are refused, and nothing is done.
out_dir = os.path.join(WORK, "restored")
expect(1, "8: restore with a file but no --path", "restore", cat, out_dir, "src/Docs/f1.txt",
       err=["unexpected extra words: src/Docs/f1.txt", "--path", "nothing was done"])
if os.path.exists(out_dir) and os.listdir(out_dir):
    bad("8: the refused restore restored files")
expect(1, "8: drive-rename unquoted", "drive-rename", cat, "Blue WD", "Green", "2TB",
       err=["unexpected extra words: 2TB", "Put names with spaces in quotes"], no_err="--path")
expect(1, "8: drive-location unquoted", "drive-location", cat, "Blue WD", "Box", "4", "top", "shelf",
       err="unexpected extra words: 4 top shelf")
expect(1, "8: star with a word too many", "star", cat, "src", "Docs", "f1.txt", err="unexpected extra words: f1.txt")
expect(1, "8: star ROOT/PATH and a word more", "star", cat, "src/Docs", "f1.txt", err="unexpected extra words: f1.txt")
expect(1, "8: status with an unquoted name", "status", cat, "Blue", "WD", err="unexpected extra words: WD")
expect(1, "8: scan with a word", "scan", cat, "src", err="unexpected extra words: src")
o, _ = expect(0, "8: nothing was renamed or starred", "drives", cat, out='Blue WD', no_out=["Green", "Box"])
expect(0, "8: stars", "stars", cat, no_out="Docs")
# The right forms still work.
expect(0, "8: drive-location quoted", "drive-location", cat, "Blue WD", "Box 4 top shelf", out="Box 4 top shelf")
expect(0, "8: star ROOT/PATH", "star", cat, "src/Docs/f1.txt")
expect(0, "8: unstar root and path", "unstar", cat, "src", "Docs/f1.txt")
expect(0, "8: status with the name quoted", "status", cat, "Blue WD")
rc, o, e = run("restore", cat, out_dir, "--path", "src/Docs/f1.txt")
if rc != 0 or not glob.glob(os.path.join(out_dir, "**", "f1.txt"), recursive=True):
    bad("8: restore --path did not restore f1.txt (exit %d)\n%s%s" % (rc, o, e))

# 5: the folder already is that drive: nothing to do, no --wiped.
expect(0, "5: the same drive again", "drive", cat, blue, "Blue WD", out='already is the drive "Blue WD"; nothing to do',
       no_err="--wiped")
expect(0, "5: --wiped of itself", "drive", cat, blue, "--wiped", "Blue WD", "--yes", out="nothing to do",
       no_err=["marked missing", "Set up the disk"])
o, _ = expect(0, "5: nothing marked missing", "pending", cat, "Blue WD")
if "f1.txt" in o or "f2.txt" in o:
    bad("5: copies on Blue WD were marked missing\n" + o)
expect(1, "5: another name", "drive", cat, blue, "Red", err=['already is the drive "Blue WD"', "drive-rename"],
       no_err="--wiped")
# A folder with no drive ID, under a name taken while that drive is plugged
# in: no --wiped, which would give a plugged-in drive's ID to this one
# (critique 0.23.0, U01); where it is plugged in is said.
expect(1, "5: a new folder under a taken name", "drive", cat, green, "Blue WD", err="plugged in at",
       no_err="--wiped")
expect(0, "set up Green", "drive", cat, green, "Green")
expect(1, "5: --wiped of another drive on a set-up folder", "drive", cat, green, "--wiped", "Blue WD", "--yes",
       err='already is the drive "Green"', no_err="Set up the disk")
o, _ = expect(0, "5: Blue WD still holds its copies", "pending", cat, "Blue WD")
if "f1.txt" in o:
    bad("5: --wiped on Green's folder marked Blue WD's copies missing\n" + o)

# 28: a drive in a backup root, holding one, or being one, is refused.
inside = os.path.join(src, "BackupHere")
os.makedirs(inside)
expect(1, "28: a drive inside a backup root", "drive", cat, inside, "Inside", err=["inside the backup root", src])
expect(1, "28: a drive holding a backup root", "drive", cat, WORK, "Home", err=["holds the backup root", src])
expect(1, "28: a drive that is a backup root", "drive", cat, src, "Root", err="is the backup root")
o, _ = expect(0, "28: none was set up", "drives", cat, no_out=["Inside", "Home", "Root"])
if glob.glob(os.path.join(inside, "BRODALF", "*", "BRODALF.media")):
    bad("28: a drive ID file was written inside the root")
os.rmdir(inside)

# 9: an extra place's forecast counts files in the backup's order (smallest
# first), so the backup copies what it said. The names run the other way
# from the sizes.
place = os.path.join(WORK, "place")
os.makedirs(place)
for i in range(40):
    write_bytes(os.path.join(src, "Star", "s%02d.bin" % i), (39 - i) * 20 * 1024 + 10 * 1024, i)
expect(0, "scan the starred files", "scan", cat)
expect(0, "9: an extra place", "place", cat, place, "Cloud folder on this PC")
expect(None, "9: a first backup to it (its own files)", "backup", cat, "Cloud folder on this PC")
pj = as_json(run("places", cat, "--json")[1], "9: places --json")
pj = pj[0] if isinstance(pj, list) and pj else pj
own = pj.get("own_bytes", 0) + pj.get("next_db_bytes", 0) if isinstance(pj, dict) else 0
expect(0, "9: star them", "star", cat, "src", "Star")
limit_kb = (own + 4 * 1024 * 1024) // 1024 + 1
expect(0, "9: a limit", "place-limit", cat, "Cloud folder on this PC", "%dKB" % limit_kb)
pj = as_json(run("places", cat, "--json")[1], "9: places --json")
pj = pj[0] if isinstance(pj, list) and pj else pj
waiting = pj.get("waiting_files", -1) if isinstance(pj, dict) else -1
bj = as_json(run("backup", cat, "Cloud folder on this PC", "--json")[1], "9: backup --json")
copied = bj.get("files_copied", -2) if isinstance(bj, dict) else -2
if waiting != copied or copied < 15:
    bad("9: places said %d go, the backup copied %d" % (waiting, copied))

# 28: drive-lost on an extra place speaks of no copies fewer.
o, e = expect(0, "28: drive-lost on an extra place", "drive-lost", cat, "Cloud folder on this PC", "lost", "--yes",
              out=['the extra place "Cloud folder on this PC" is marked lost', "no file has"],
              no_out=["copy fewer", "copies fewer", "sets shows what needs backing up again"],
              no_err=["copy fewer", "will be backed up again"])
expect(0, "found again", "drive-found", cat, "Cloud folder on this PC")

# 21: the cut-short hint names the drive, as it can be pasted.
media = glob.glob(os.path.join(blue, "BRODALF", "*", "BRODALF.media"))[0]
ids = dict(l.split("=", 1) for l in open(media).read().splitlines() if "=" in l)
write(cat + ".job", "BRODALF jobs running, format 1\ncatalog\t%s\njob\t1765100000000\tbackup\t%s\tBlue WD\t\n"
      % (ids["catalog_uuid"], ids["media_uuid"]))
expect(0, "21: the cut-short hint", "status", cat, err=['verify %s "Blue WD" --unread' % cat], no_err="<drive>")
expect(0, "21: told, so forgotten", "backup", cat, "Blue WD", err="was cut short")
# Swapped arguments: said, with the command as it should be.
expect(1, "21: swapped arguments", "backup", "Blue WD", cat,
       err=["the database comes right after the command", 'brodalf-cli backup %s "Blue WD"' % cat],
       no_err="brodalf-cli new Blue WD")
expect(1, "21: no database there", "status", os.path.join(WORK, "no such.brodalf"),
       err='brodalf-cli new "%s" <folder' % os.path.join(WORK, "no such.brodalf"))
# Nothing fits: no hint to keep more free than now.
expect(0, "21: keep much free", "option", cat, "reserve_mb", "1048576")
tiny = os.path.join(WORK, "tiny")
os.makedirs(tiny)
o, e = expect(0, "21: a drive where nothing fits", "drive", cat, tiny, "Tiny", err="nothing will fit")
m = re.search(r"reserve_mb (\d+)MB", e)
if m and int(m.group(1)) >= 1048576:
    bad("21: nothing fits suggests keeping %s MB free, not less than now\n%s" % (m.group(1), e))

# 7: a drive with no room takes in whole copies it holds that the database
# does not know: the database as before a backup, the drive as after it.
before = os.path.join(WORK, "before.brodalf")
expect(0, "keep less free", "option", cat, "reserve_mb", "0")
red = os.path.join(WORK, "red")
os.makedirs(red)
expect(0, "set up Red", "drive", cat, red, "Red")
shutil.copyfile(cat, before)
o, _ = expect(None, "back up to Red", "backup", cat, "Red", "--json")
rev = as_json(o, "backup to Red").get("catalog_revision", 0)
shutil.copyfile(before, cat)
for f in glob.glob(os.path.join(red, "BRODALF", "*", "*-r%08d*" % rev)):
    os.remove(f)  # as if the backup was cut short before its save
expect(0, "7: no room on Red", "option", cat, "reserve_mb", "1048576")
o, e = expect(0, "7: backup to a full Red", "backup", cat, "Red", out=re.compile("0 copied .*, [0-9]+ already there"),
              no_out=["did not fit", "nothing new since"])
m = re.search(r"([0-9]+) already there", o)
if not m or int(m.group(1)) < 40:
    bad("7: the copies on Red were not all taken in\n%s%s" % (o, e))
o, _ = expect(0, "7: Red holds them now", "pending", cat, "Red", out="nothing")
expect(0, "keep the default free", "option", cat, "reserve_mb", "512")

# 29: --shadow-copy is Windows' own.
expect(0, "29: scan --shadow-copy", "scan", cat, "--shadow-copy", out="--shadow-copy works only on Windows")
# A RAM disk is warned about.
shm = "/dev/shm"
if os.path.isdir(shm) and os.access(shm, os.W_OK) and fs_type(shm) in ("tmpfs", "ramfs"):
    ram = os.path.join(shm, "brodalf-022a-%d" % os.getpid())
    os.makedirs(ram)
    try:
        expect(0, "29: a RAM disk drive", "drive", cat, ram, "RAM disk", out="RAM disk (tmpfs)")
    finally:
        shutil.rmtree(ram, ignore_errors=True)
if fs_type(WORK) not in ("tmpfs", "ramfs"):
    os.makedirs(os.path.join(WORK, "plain"))
    expect(0, "29: no RAM disk note for a disk", "drive", cat, os.path.join(WORK, "plain"), "Plain", no_out="RAM disk")

# 14: turning on the database file's encryption says what scripts need.
expect(0, "a passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
expect(0, "14: encrypt-database on", "encrypt-database", cat, "on", env=P,
       out=["BRODALF_PASSPHRASE", "stops and backs up nothing"])

# 24: a wrong passphrase, with --json.
rc, o, e = run("status", cat, "--json", env={"BRODALF_PASSPHRASE": "not it"})
j = as_json(o, "24: status --json with a wrong passphrase")
if rc != 1 or not isinstance(j, dict) or j.get("error", {}).get("kind") != "wrong_passphrase":
    bad("24: wrong passphrase: exit %d\n%s%s" % (rc, o, e))

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
