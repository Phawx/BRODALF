#!/usr/bin/env python3
"""Family C of the 0.24.0 fix check (helper h1): paths that change.

U197  root-move one folder up or down: every per-path setting (skip lines at
      any depth, the root's top level included, folders set to be encrypted,
      stars) follows, also for a folder that holds only left-out files.
U202  a left-out file or folder renamed, or a folder above it that holds only
      left-out files: it stays left out, or the scan says so.
U03   a root where (nearly) every known file turned into a folder, or a
      folder into a file: not held as an emptied root.
U204  a renamed folder of empty files pairs whatever the scan order.

Run as  cli_fixes_024h1.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys
import time
import unicodedata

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
                       timeout=180)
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


def on_drive(drive, root):
    """Paths of the copies of root's files on drive, relative to the root's folder there."""
    found = []
    top = os.path.join(drive, "BRODALF")
    for dirpath, _, files in os.walk(top):
        parts = os.path.relpath(dirpath, top).split(os.sep)
        if len(parts) < 2 or parts[1] != root:
            continue
        for f in files:
            found.append("/".join(parts[2:] + [f]))
    return sorted(found)


def setup(name, files, encrypt=False):
    """A database with one root holding files (path -> text), scanned, and a drive."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, "R")
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    os.makedirs(drive)
    expect(0, name + ": new", "new", cat, src)
    expect(0, name + ": scan", "scan", cat)
    if encrypt:
        expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, name + ": drive", "drive", cat, drive, "Red")
    return base, src, cat, drive



def all_on_drive(drive):
    """Every file under the drive's BRODALF folder, relative to it."""
    top = os.path.join(drive, "BRODALF")
    return sorted(os.path.relpath(os.path.join(d, f), top).replace(os.sep, "/") for d, _, fs in os.walk(top) for f in fs)


def scan_json(what, cat, code=0):
    o, _ = expect(code, what, "scan", cat, "--json")
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: scan --json: %r" % (what, o))
        return {}


# ---- U03: a root whose only file turned into a folder (the finding's own
# regression test, taken literally), and the reverse.
base, src, cat, drive = setup("u03", {"x": "the old file x " * 20})
expect(0, "u03: back up", "backup", cat, drive)
os.remove(os.path.join(src, "x"))
write(os.path.join(src, "x", "y", "z.txt"), "inside the new folder " * 20)
expect(0, "u03: scan", "scan", cat, out="a file is a folder now: x", no_out="is there, but")
expect(0, "u03: deleted lists x", "deleted", cat, out="R/x ")
expect(0, "u03: backup copies z.txt", "backup", cat, drive, out=["1 copied", ", 0 failed"], no_out="nothing to back up")
# Beside the old file's copy (backup.c puts the new kind under .versions).
if not [c for c in all_on_drive(drive) if c.endswith("R/x/y/z.txt") or c.endswith("R/x/y/z.v1.txt")]:
    bad("u03: z.txt has no copy: %r" % all_on_drive(drive))
dest = os.path.join(base, "dest")
os.makedirs(dest)
expect(0, "u03: restore --deleted", "restore", cat, dest, "--deleted")
got = [os.path.join(d, f) for d, _, fs in os.walk(dest) for f in fs]
if not any(open(g).read().startswith("the old file x") for g in got):
    bad("u03: the old file x was not restored: %r" % got)
expect(0, "u03: backup again", "backup", cat, drive, out="nothing new")
# Most of a root's files in a folder that becomes a file.
files = {"d/f%02d.txt" % i: "file %d " % i * 10 for i in range(30)}
files["keep.txt"] = "keep"
base, src, cat, drive = setup("u03b", files)
expect(0, "u03b: back up", "backup", cat, drive)
shutil.rmtree(os.path.join(src, "d"))
write(os.path.join(src, "d"), "a file now " * 20)
expect(0, "u03b: scan", "scan", cat, no_out="is there, but")
expect(0, "u03b: deleted lists the folder's files", "deleted", cat, out=["R/d/f00.txt", "R/d/f29.txt"])
expect(0, "u03b: backup copies d", "backup", cat, drive, out=", 0 failed", no_out="nothing to back up")
if not [c for c in all_on_drive(drive) if c.endswith("R/d") or c.endswith("R/d.v1")]:
    bad("u03b: the new file d has no copy: %r" % all_on_drive(drive))
# The guard still holds a root that really was emptied.
base, src, cat, drive = setup("u03c", {"f%02d.txt" % i: "file %d " % i * 10 for i in range(12)})
expect(0, "u03c: back up", "backup", cat, drive)
for i in range(12):
    os.remove(os.path.join(src, "f%02d.txt" % i))
write(os.path.join(src, "x", "new.txt"), "new")
# "none of the 12 files", not "12 of the 12 files ... are not" (critique 0.25.0, 31).
expect(2, "u03c: an emptied root is still held", "scan", cat, out="is there, but none of the 12 files")

# ---- U197: root-move one folder up or down. Every per-path setting follows:
# skip lines at the top of the root and deeper, one for a folder that holds
# only left-out files, folders set to be encrypted and stars.
def u197_root(name, top="R", within=""):
    """A root `top` in WORK/name with a left-out file at its top, a left-out
    folder, a folder of only left-out files, an encrypted folder and a
    starred one; scanned, backed up to a drive and an extra place."""
    base = os.path.join(WORK, name)
    src = os.path.join(base, within, top)
    files = {"top.pw": "top secret " * 20, "vm/disk.img": "vm disk " * 50, "Only/x.pw": "only passwords " * 20,
             "P/p1.txt": "private one " * 30, "T/t1.txt": "taxes one " * 30, "keep.txt": "keep " * 30,
             "Docs/d1.txt": "doc one " * 30, "Docs/d2.txt": "doc two " * 30}
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    drive = os.path.join(base, "drive")
    place = os.path.join(base, "place")
    os.makedirs(drive)
    os.makedirs(place)
    expect(0, name + ": new", "new", cat, src)
    for line in ("/top.pw", "/vm/", "/Only/x.pw"):
        expect(0, name + ": skip " + line, "skip", cat, "--root", top, "--add", line)
    expect(0, name + ": scan", "scan", cat)
    expect(0, name + ": passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, name + ": encrypt P", "encrypt-folder", cat, top, "P", env=P)
    expect(0, name + ": star T", "star", cat, top, "T")
    expect(0, name + ": drive", "drive", cat, drive, "Red")
    expect(0, name + ": place", "place", cat, place, "Cloud folder on this PC")
    expect(None, name + ": back up", "backup", cat, drive, env=P)
    expect(None, name + ": back up the place", "backup", cat, place, env=P)
    return base, src, cat, drive, place


def no_left_out_copied(what, drive, root):
    bad_ones = [c for c in all_on_drive(drive) if ("/%s/" % root) in "/" + c and
                (c.endswith(".pw") or c.endswith(".pw.bdenc") or "disk.img" in c)]
    if bad_ones:
        bad("%s: left-out files reached the drive: %r" % (what, bad_ones))


def no_plain_private(what, drive):
    plain = [c for c in all_on_drive(drive) if "/P/" in c and not c.endswith(".bdenc")]
    if plain:
        bad("%s: plain copies of the encrypted folder: %r" % (what, plain))


# Up, the finding's way: the root copied into N/R, then pointed at N.
base, src, cat, drive, place = u197_root("u197up")
n = os.path.join(base, "N")
shutil.copytree(src, os.path.join(n, "R"))
shutil.rmtree(src)
expect(0, "u197up: root-move", "root-move", cat, "R", n)
write(os.path.join(n, "R", "P", "p2.txt"), "private two " * 30)
write(os.path.join(n, "R", "T", "t2.txt"), "taxes two " * 30)
write(os.path.join(n, "sibling.txt"), "a file beside the old root " * 10)
expect(0, "u197up: scan", "scan", cat,
       out=["left out still, where it is now: /R/top.pw (was /top.pw)", "left out still, where it is now: /R/vm/ (was /vm/)",
            "left out still, where it is now: /R/Only/x.pw (was /Only/x.pw)", "the star on R/T moved with its files to R/R/T",
            "R/P moved, and is still encrypted where its files are now: R/R/P"],
       no_out=["moved into a folder set to be encrypted", "is set to be encrypted, but nothing", "is starred, but nothing"])
expect(0, "u197up: skip list", "skip", cat, "--root", "R", out=["/R/top.pw", "/R/vm/", "/R/Only/x.pw"])
o, _ = expect(None, "u197up: preview", "preview", cat, drive)
expect(None, "u197up: back up", "backup", cat, drive, env=P)
no_left_out_copied("u197up", drive, "R")
no_plain_private("u197up", drive)
if not [c for c in all_on_drive(drive) if c.endswith("R/R/P/p2.txt.bdenc")]:
    bad("u197up: no encrypted copy of the new private file: %r" % all_on_drive(drive))
expect(None, "u197up: back up the place", "backup", cat, place, env=P)
if not [c for c in all_on_drive(place) if c.endswith("R/R/T/t2.txt")]:
    bad("u197up: the new starred file did not reach the place: %r" % all_on_drive(place))
expect(0, "u197up: scan again says nothing more", "scan", cat, no_out=["left out still", "moved with its files"])

# Up by the paths: the root pointed at the folder it is in.
base, src, cat, drive, place = u197_root("u197pathup", top="R", within="A")
expect(0, "u197pathup: root-move", "root-move", cat, "R", os.path.join(base, "A"))
write(os.path.join(src, "P", "p2.txt"), "private two " * 30)
expect(0, "u197pathup: scan", "scan", cat, out=["left out still, where it is now: /R/top.pw (was /top.pw)",
                                               "still encrypted where its files are now: R/R/P"])
expect(None, "u197pathup: back up", "backup", cat, drive, env=P)
no_left_out_copied("u197pathup", drive, "R")
no_plain_private("u197pathup", drive)

# Down by the paths: the root pointed at a folder inside it. What is outside
# the new root is set aside, and comes back when the root is pointed back up.
base = os.path.join(WORK, "u197down")
src = os.path.join(base, "D")
for rel, text in {"Sub/top.pw": "sub secret " * 20, "Sub/vm/disk.img": "vm " * 60, "Sub/Only/x.pw": "only " * 30,
                  "Sub/P/p1.txt": "private " * 30, "Sub/T/t1.txt": "taxes " * 30, "Sub/k%d.txt": "",
                  "out.pw": "outside secret " * 20, "Out/o1.txt": "outside private " * 20}.items():
    write(os.path.join(src, rel), text or "keep %s " % rel * 20)
for i in range(6):
    write(os.path.join(src, "Sub", "f%d.txt" % i), "sub file %d " % i * 20)
cat = os.path.join(base, "c.brodalf")
drive = os.path.join(base, "drive")
os.makedirs(drive)
expect(0, "u197down: new", "new", cat, src)
for line in ("/Sub/top.pw", "/Sub/vm/", "/Sub/Only/x.pw", "/out.pw"):
    expect(0, "u197down: skip " + line, "skip", cat, "--root", "D", "--add", line)
expect(0, "u197down: scan", "scan", cat)
expect(0, "u197down: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
expect(0, "u197down: encrypt Sub/P", "encrypt-folder", cat, "D", "Sub/P", env=P)
expect(0, "u197down: encrypt Out", "encrypt-folder", cat, "D", "Out", env=P)
expect(0, "u197down: star Sub/T", "star", cat, "D", "Sub/T")
expect(0, "u197down: drive", "drive", cat, drive, "Red")
expect(None, "u197down: back up", "backup", cat, drive, env=P)
expect(0, "u197down: root-move down", "root-move", cat, "D", os.path.join(src, "Sub"))
write(os.path.join(src, "Sub", "P", "p2.txt"), "private two " * 30)
write(os.path.join(src, "Sub", "Out", "o.txt"), "not the outside folder " * 10)
write(os.path.join(src, "Sub", "out.pw"), "a file with the outside name " * 10)
expect(None, "u197down: scan", "scan", cat,
       out=["left out still, where it is now: /top.pw (was /Sub/top.pw)", "left out still, where it is now: /vm/ (was /Sub/vm/)",
            "left out still, where it is now: /Only/x.pw (was /Sub/Only/x.pw)",
            "left out, but outside the backup root now: /out.pw", "the star on D/Sub/T moved with its files to D/T",
            "D/Sub/P moved, and is still encrypted where its files are now: D/P",
            "D/Out is set to be encrypted and is outside the backup root now"],
       no_out=["moved into a folder set to be encrypted", "D/../Out is set to be encrypted, but nothing"])
o, _ = expect(0, "u197down: skip list", "skip", cat, "--root", "D", out=["/top.pw", "/vm/", "/Only/x.pw", "../out.pw"])
if "\n/out.pw" in "\n" + o:
    bad("u197down: the outside line still leaves out a file in the new root: %r" % o)
expect(None, "u197down: back up", "backup", cat, drive, env=P)
copies = all_on_drive(drive)
if [c for c in copies if c.endswith("D/top.pw") or "D/vm/" in c or "Only/x.pw" in c]:
    bad("u197down: left-out files reached the drive: %r" % copies)
if not [c for c in copies if c.endswith("D/P/p2.txt.bdenc")]:
    bad("u197down: no encrypted copy of the new private file: %r" % copies)
if not [c for c in copies if c.endswith("D/out.pw")] or not [c for c in copies if c.endswith("D/Out/o.txt")]:
    bad("u197down: files in the new root with an outside setting's name were not backed up as before: %r" % copies)
expect(0, "u197down: scan again is quiet", "scan", cat, no_out=["is set to be encrypted, but nothing", "left out still"])
# And back up: what was set aside comes back.
os.rename(os.path.join(src, "Sub", "out.pw"), os.path.join(base, "moved-away.pw"))
shutil.rmtree(os.path.join(src, "Sub", "Out"))
write(os.path.join(src, "Out", "o2.txt"), "outside private two " * 20)
write(os.path.join(src, "out.pw"), "outside secret changed " * 20)
expect(0, "u197down: root-move back up", "root-move", cat, "D", src)
expect(None, "u197down: scan after moving back up", "scan", cat,
       out=["left out still, where it is now: /Sub/top.pw (was /top.pw)", "left out still, where it is now: /out.pw",
            "still encrypted where its files are now: D/Out"])
expect(0, "u197down: skip list back up", "skip", cat, "--root", "D", out=["/Sub/top.pw", "/Sub/vm/", "/Sub/Only/x.pw"],
       no_out="../")
expect(None, "u197down: back up after moving back", "backup", cat, drive, env=P)
copies = all_on_drive(drive)
if not [c for c in copies if c.endswith("D/Out/o2.txt.bdenc")] or [c for c in copies if c.endswith("D/Out/o2.txt")]:
    bad("u197down: the outside encrypted folder is not encrypted again: %r" % copies)
for c in copies:
    if c.endswith(".pw"):
        with open(os.path.join(drive, "BRODALF", c)) as f:
            if "outside secret" in f.read():
                bad("u197down: the left-out file outside the moved-down root reached the drive: " + c)

# Down the other way: a folder of the root copied elsewhere, then the root
# pointed at the copy (no path says how; the files do).
base, src, cat, drive, place = u197_root("u197copydown", top="R")
e = os.path.join(base, "E")
shutil.copytree(os.path.join(src, "Docs"), e)
expect(0, "u197copydown: root-move", "root-move", cat, "R", e)
expect(None, "u197copydown: scan", "scan", cat, out="is now a folder inside the one it was",
       no_out="moved into a folder set to be encrypted")
expect(0, "u197copydown: skip list", "skip", cat, "--root", "R", out=["../top.pw", "../vm/"])

# ---- U202: a left-out file or folder renamed itself, or a folder above it
# that holds only left-out files: still left out.
rnd = __import__("random").Random(202)


def noise(n):
    return "".join(rnd.choice("abcdefghijklmnopqrstuvwxyz ") for _ in range(n))


base, src, cat, drive = setup("u202", {"Projects/vm/disk.img": noise(3000), "Projects/vm/disk.vmx": noise(500),
                                       "Projects/diary.txt": noise(400), "Projects/code/main.c": noise(300),
                                       "Big/movie.mkv": noise(2000), "Big/readme.txt": noise(100),
                                       "Media/clip.mkv": noise(1500), "keep.txt": noise(200)})
expect(None, "u202: back up", "backup", cat, drive)
for line in ("/Projects/vm/", "/Projects/diary.txt", "/Big/movie.mkv", "/Media/clip.mkv"):
    expect(0, "u202: leave out " + line, "skip", cat, "--root", "R", "--add", line)
expect(0, "u202: scan after leaving out", "scan", cat)
os.rename(os.path.join(src, "Projects", "vm"), os.path.join(src, "Projects", "vm-old"))
os.rename(os.path.join(src, "Projects", "diary.txt"), os.path.join(src, "Projects", "diary-2026.txt"))
os.rename(os.path.join(src, "Big", "movie.mkv"), os.path.join(src, "Big", "film.mkv"))
os.rename(os.path.join(src, "Media"), os.path.join(src, "Media-2026"))
expect(0, "u202: scan after the renames", "scan", cat,
       out=["left out still, where it is now: /Projects/vm-old/ (was /Projects/vm/)",
            "left out still, where it is now: /Projects/diary-2026.txt (was /Projects/diary.txt)",
            "left out still, where it is now: /Big/film.mkv (was /Big/movie.mkv)",
            "left out still, where it is now: /Media-2026/clip.mkv (was /Media/clip.mkv)"])
expect(0, "u202: skip list", "skip", cat, "--root", "R",
       out=["/Projects/vm-old/", "/Projects/diary-2026.txt", "/Big/film.mkv", "/Media-2026/clip.mkv"])
expect(None, "u202: preview copies nothing", "preview", cat, drive, out="to copy: 0 files")
expect(None, "u202: backup", "backup", cat, drive)
got = [c for c in on_drive(drive, "R") if "vm-old" in c or "diary-2026" in c or "film" in c or "Media-2026" in c]
if got:
    bad("u202: renamed left-out files were copied: %r" % got)
# A copy of a left-out file made beside it, the original still there: the
# line stays where it is (the copy is the user's new file).
shutil.copytree(os.path.join(src, "Projects", "vm-old"), os.path.join(src, "vm-copy"))
expect(0, "u202: scan after copying", "scan", cat, no_out="left out still")
expect(0, "u202: skip list after copying", "skip", cat, "--root", "R", out="/Projects/vm-old/", no_out="vm-copy")
# A line written before the first scan (nothing of it in the database):
# renamed, it cannot be followed, but the scan says so, once.
base, src, cat, drive = setup("u202b", {"keep.txt": "keep"})
write(os.path.join(src, "secret", "a.pw"), "a password")
write(os.path.join(src, "notes.pw"), "notes")
expect(0, "u202b: leave out secret", "skip", cat, "--root", "R", "--add", "/secret/")
expect(0, "u202b: leave out notes.pw", "skip", cat, "--root", "R", "--add", "/notes.pw")
expect(0, "u202b: scan", "scan", cat)
os.rename(os.path.join(src, "secret"), os.path.join(src, "secret-old"))
os.rename(os.path.join(src, "notes.pw"), os.path.join(src, "notes-old.pw"))
# Since 0.26.1 what a line of its own leaves out is followed under its new
# name (critique 0.26.0, 9): nothing of it is taken into the backup.
expect(0, "u202b: scan after the renames", "scan", cat,
       out=["left out still, where it is now: /secret-old/ (was /secret/)",
            "left out still, where it is now: /notes-old.pw (was /notes.pw)", " 0 new,"],
       no_out="no longer there")
# Written anew under another name, the old one gone: another file, so said.
os.unlink(os.path.join(src, "notes-old.pw"))
shutil.rmtree(os.path.join(src, "secret-old"))
time.sleep(0.05)
write(os.path.join(src, "third.pw"), "notes, written anew")
write(os.path.join(src, "fourth", "a.pw"), "a password, written anew")
expect(2, "u202b: scan with others in their place", "scan", cat,
       out=["R/secret-old is left out, but it is no longer there: if it was renamed or moved, it is backed up again",
            "R/notes-old.pw is left out, but it is no longer there"])
expect(0, "u202b: scan again is quiet", "scan", cat, no_out="no longer there")
# Gone with nothing new: nothing to say.
base, src, cat, drive = setup("u202c", {"keep.txt": "keep"})
write(os.path.join(src, "tmp", "big.bin"), "big")
expect(0, "u202c: leave out tmp", "skip", cat, "--root", "R", "--add", "/tmp/")
expect(0, "u202c: scan", "scan", cat)
shutil.rmtree(os.path.join(src, "tmp"))
expect(0, "u202c: scan after deleting it", "scan", cat, no_out="no longer there")

# ---- U204: a renamed folder of empty files (and of files alike) is moved,
# whatever order the scan meets them in, and sets off no guard.
for tag, names in (("a", ["empty%02d.py" % i for i in range(30)]), ("b", ["empty%d.py" % i for i in range(1, 31)]),
                   ("c", ["empty%02d.py" % i for i in range(10, 40)]), ("d", ["e%03d" % i for i in range(0, 120, 3)]),
                   ("e", ["z%d" % i for i in range(17)] + ["sub/a%d" % i for i in range(20)])):
    files = {"x%02d.txt" % j: "x %d" % j for j in range(70)}
    files.update({"proj/" + n: "" for n in names})
    files["proj/same1.txt"] = files["proj/same2.txt"] = "the same"
    base, src, cat, drive = setup("u204" + tag, files)
    expect(0, "u204%s: back up" % tag, "backup", cat, drive)
    os.rename(os.path.join(src, "proj"), os.path.join(src, "project"))
    j = scan_json("u204%s: scan after rename" % tag, cat)
    if j.get("files_deleted") != 0 or j.get("files_new") != 0 or j.get("files_moved") != len(names) + 2:
        bad("u204%s: renamed folder of %d empty files: %r" % (tag, len(names), j))
    expect(0, "u204%s: backup is not stopped" % tag, "backup", cat, drive, no_err="many files changed",
           out="nothing new")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
