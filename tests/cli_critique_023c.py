#!/usr/bin/env python3
"""The command line's side of family C of the 0.23.0 full pass: paths that
change (renamed or moved folders, roots pointed elsewhere, files that turn
into folders) and the settings tied to a path (stars, folders set to be
encrypted, left-out files, damage found by the bit-rot check).

Run as  cli_critique_023c.py <brodalf-cli> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys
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


# U154, U164: a folder set to be encrypted and starred, renamed: the marks go with it.
base, src, cat, drive = setup("u154", {"Secret/a.txt": "alpha " * 50, "Secret/b.txt": "beta " * 50,
                                       "Taxes/t.txt": "taxes " * 50, "other.txt": "other " * 50}, encrypt=True)
place = os.path.join(base, "place")
os.makedirs(place)
expect(0, "u154: encrypt", "encrypt-folder", cat, "R", "Secret", env=P)
expect(0, "u164: star", "star", cat, "R", "Taxes")
expect(0, "u164: place", "place", cat, place, "Cloud folder on this PC")
expect(None, "u154: back up", "backup", cat, drive, env=P)
expect(None, "u164: back up the place", "backup", cat, place, env=P)
os.rename(os.path.join(src, "Secret"), os.path.join(src, "Secret-2025"))
os.rename(os.path.join(src, "Taxes"), os.path.join(src, "Taxes-2025"))
write(os.path.join(src, "Secret-2025", "salary.txt"), "salary " * 50)
write(os.path.join(src, "Taxes-2025", "receipt.txt"), "receipt " * 50)
expect(0, "u154: scan after rename", "scan", cat, out=["still encrypted where its files are now: R/Secret-2025",
                                                       "the star on R/Taxes moved with its files to R/Taxes-2025"])
expect(0, "u154: encrypted-folders", "encrypted-folders", cat, out="R/Secret-2025", no_out="no longer in the database")
expect(None, "u154: back up after rename", "backup", cat, drive, env=P)
copies = on_drive(drive, "R")
plain = [c for c in copies if c.startswith("Secret") and not c.endswith(".bdenc")]
if plain or "Secret-2025/salary.txt.bdenc" not in copies:
    bad("u154: plain or missing copies under the renamed folder: %r" % copies)
expect(None, "u164: back up the place after rename", "backup", cat, place, env=P)
if "Taxes-2025/receipt.txt" not in on_drive(place, "R"):
    bad("u164: the new starred file did not reach the place: %r" % on_drive(place, "R"))
# A mark that can follow nothing is named at every scan.
shutil.rmtree(os.path.join(src, "Taxes-2025"))
os.makedirs(os.path.join(src, "elsewhere"))
expect(2, "u164: scan after the starred folder is gone", "scan", cat,
       out="R/Taxes-2025 is starred, but nothing is there now")

# U202: a left-out folder and file stay left out when the folder above them is renamed.
base, src, cat, drive = setup("u202", {"Projects/vm/disk.img": "vm disk " * 200, "Projects/diary.txt": "dear diary " * 20,
                                       "Projects/code/main.c": "int main;" * 20, "Projects/notes.txt": "notes " * 30})
expect(0, "u202: leave out vm", "skip", cat, "--root", "R", "--add", "/Projects/vm/")
expect(0, "u202: leave out the diary", "skip", cat, "--root", "R", "--add", "/Projects/diary.txt")
expect(0, "u202: scan", "scan", cat)
expect(None, "u202: back up", "backup", cat, drive)
os.rename(os.path.join(src, "Projects"), os.path.join(src, "Projects-2026"))
expect(0, "u202: scan after rename", "scan", cat, out="left out still, where it is now: /Projects-2026/vm/")
o, _ = expect(0, "u202: skip list", "skip", cat, "--root", "R", out=["/Projects-2026/vm/", "/Projects-2026/diary.txt"])
o, _ = expect(None, "u202: preview", "preview", cat, drive)
if "vm" in o or "diary" in o:
    bad("u202: a left-out file is to be copied\n" + o)
expect(None, "u202: back up after rename", "backup", cat, drive)
copies = on_drive(drive, "R")
if any("vm/" in c or "diary" in c for c in copies):
    bad("u202: a left-out file was copied: %r" % copies)

# U197: a root pointed one folder up (its files now in <root>/Documents) keeps
# its encrypted folder, its star and its left-out file.
base, src, cat, drive = setup("u197", {"P/a.txt": "private a " * 30, "P/x.pw": "passwords " * 30,
                                       "T/t.txt": "taxes t " * 30, "top.txt": "top " * 30}, encrypt=True)
place = os.path.join(base, "place")
os.makedirs(place)
expect(0, "u197: encrypt P", "encrypt-folder", cat, "R", "P", env=P)
expect(0, "u197: star T", "star", cat, "R", "T")
expect(0, "u197: skip P/x.pw", "skip", cat, "--root", "R", "--add", "/P/x.pw")
expect(0, "u197: place", "place", cat, place, "Cloud folder on this PC")
expect(0, "u197: scan", "scan", cat)
expect(None, "u197: back up", "backup", cat, drive, env=P)
expect(None, "u197: back up the place", "backup", cat, place, env=P)
n = os.path.join(base, "N")
shutil.copytree(src, os.path.join(n, "R"))
shutil.rmtree(src)
expect(0, "u197: root-move", "root-move", cat, "R", n)
write(os.path.join(n, "R", "P", "new.txt"), "new private " * 30)
write(os.path.join(n, "R", "T", "new.txt"), "new taxes " * 30)
expect(0, "u197: scan after root-move", "scan", cat)
expect(None, "u197: back up after root-move", "backup", cat, drive, env=P)
copies = on_drive(drive, "R")
if [c for c in copies if "/P/" in "/" + c and not c.endswith(".bdenc")]:
    bad("u197: plain copies under P: %r" % copies)
if any("x.pw" in c for c in copies):
    bad("u197: the left-out file was copied: %r" % copies)
expect(None, "u197: back up the place after root-move", "backup", cat, place, env=P)
if not any(c.endswith("T/new.txt") for c in on_drive(place, "R")):
    bad("u197: the new starred file did not reach the place: %r" % on_drive(place, "R"))

# U198: an encrypted, starred folder moved to another disk with a link left
# in its place, and added as a root of its own.
base, src, cat, drive = setup("u198", {"Private/%d.txt" % i: "private %d " % i * 40 for i in range(4)}, encrypt=True)
write(os.path.join(src, "keep.txt"), "keep " * 40)
expect(0, "u198: scan", "scan", cat)
place = os.path.join(base, "place")
os.makedirs(place)
expect(0, "u198: encrypt", "encrypt-folder", cat, "R", "Private", env=P)
expect(0, "u198: star", "star", cat, "R", "Private")
expect(0, "u198: place", "place", cat, place, "Cloud folder on this PC")
expect(None, "u198: back up", "backup", cat, drive, env=P)
q = os.path.join(base, "Q")
shutil.move(os.path.join(src, "Private"), q)
os.symlink(q, os.path.join(src, "Private"))
expect(None, "u198: scan with the link", "scan", cat,
       out="R/Private is set to be encrypted, but it is a link now, to " + q)
expect(0, "u198: add Q", "add", cat, q)
expect(0, "u198: scan after add", "scan", cat, out="still encrypted where its files are now: Q")
expect(None, "u198: back up after add", "backup", cat, drive, env=P)
copies = on_drive(drive, "Q")
if not copies or [c for c in copies if not c.endswith(".bdenc")]:
    bad("u198: plain or no copies of Q: %r" % copies)
expect(None, "u198: back up the place after add", "backup", cat, place, env=P)
if len(on_drive(place, "Q")) != 4:
    bad("u198: the place did not get Q's files: %r" % on_drive(place, "Q"))

# U203: a file moved into a folder set to be encrypted gets an encrypted copy
# on a drive that has only a plain one; the scan names the move.
base, src, cat, drive = setup("u203", {"loose/salary.txt": "salary " * 40, "P/old.txt": "old " * 40}, encrypt=True)
expect(0, "u203: encrypt P", "encrypt-folder", cat, "R", "P", env=P)
expect(None, "u203: back up", "backup", cat, drive, env=P)
if "loose/salary.txt" not in on_drive(drive, "R"):
    bad("u203: no plain copy first: %r" % on_drive(drive, "R"))
os.rename(os.path.join(src, "loose", "salary.txt"), os.path.join(src, "P", "salary.txt"))
expect(0, "u203: scan after the move", "scan", cat, out="moved into a folder set to be encrypted: R/P/salary.txt")
expect(None, "u203: back up after the move", "backup", cat, drive, env=P)
if "P/salary.txt.bdenc" not in on_drive(drive, "R"):
    bad("u203: no encrypted copy after the move: %r" % on_drive(drive, "R"))
expect(0, "u203: encrypted-folders", "encrypted-folders", cat, out="0 with no encrypted copy yet")
# Moved out again: said too.
os.rename(os.path.join(src, "P", "salary.txt"), os.path.join(src, "loose", "salary.txt"))
expect(0, "u203: scan after moving out", "scan", cat, out="moved out of a folder set to be encrypted: R/loose/salary.txt")

# U03: a file that turns into a folder, and a folder that turns into a file.
base, src, cat, drive = setup("u03", {"Other/thing": "the old file " * 20, "dir/in.txt": "in a folder " * 20})
expect(None, "u03: back up", "backup", cat, drive)
os.remove(os.path.join(src, "Other", "thing"))
write(os.path.join(src, "Other", "thing", "in.txt"), "inside the new folder " * 20)
shutil.rmtree(os.path.join(src, "dir"))
write(os.path.join(src, "dir"), "a file now " * 20)
expect(0, "u03: scan", "scan", cat, out="a file is a folder now: Other/thing")
expect(0, "u03: deleted lists the old file", "deleted", cat, out=["R/Other/thing ", "R/dir/in.txt"])
expect(0, "u03: backup copies both new kinds", "backup", cat, drive, out=", 0 failed",
       no_out=["a file appeared", "cannot copy"])
dest = os.path.join(base, "dest")
os.makedirs(dest)
expect(0, "u03: restore --deleted", "restore", cat, dest, "--deleted")
if not os.path.isfile(os.path.join(dest, "R", "Other", "thing")) and not os.path.isfile(os.path.join(dest, "Other", "thing")):
    found = [os.path.join(d, f) for d, _, fs in os.walk(dest) for f in fs]
    bad("u03: the old file was not restored: %r" % found)
expect(0, "u03: backup again has nothing new", "backup", cat, drive, out="nothing new", no_out="a file appeared")
expect(0, "u03: scan again", "scan", cat, no_out="a file is a folder now")
# Forgetting the old file keeps the folder and what is in it.
expect(0, "u03: forget the old file", "deleted-forget", cat, "R/Other/thing", "--yes")
expect(0, "u03: versions of the folder's file", "versions", cat, "R/Other/thing/in.txt", out="v1   current")
expect(0, "u03: scan after forgetting", "scan", cat, out="0 new", no_out="a file is a folder now")

# U22, U66, U218, U134: taking a star or an encrypt mark off a path that
# has none of its own; names typed in another Unicode form.
nfd = unicodedata.normalize("NFD", "Café")
nfc = unicodedata.normalize("NFC", "Café")
base, src, cat, drive = setup("u22", {nfd + "/Łódź/f.txt": "file " * 30, "me/naïve/n.txt": "naive " * 30,
                                      "plain/p.txt": "plain " * 30}, encrypt=True)
expect(0, "u218: star by the NFC name", "star", cat, "R", nfc)
expect(0, "u218: stars lists it", "stars", cat, out="R/" + nfd)
expect(0, "u218: versions by the NFC name", "versions", cat, "R/" + nfc + "/Łódź/f.txt", out="v1")
expect(0, "u218: restore-plan --path by the NFC name", "restore-plan", cat, "--path", "R/" + nfc + "/Łódź/f.txt")
expect(1, "u22: unstar a folder inside a starred one", "unstar", cat, "R", nfc + "/Łódź",
       err="is starred through R/" + nfd, no_out="no longer starred")
expect(1, "u22: unstar a path never starred", "unstar", cat, "R", "plain", err="was not starred", no_out="no longer starred")
expect(0, "u218: unstar by the NFC name", "unstar", cat, "R", nfc, out="no longer starred")
expect(0, "u66: encrypt me", "encrypt-folder", cat, "R", "me", env=P)
expect(1, "u66: plain-folder inside an encrypted folder", "plain-folder", cat, "R", "me/naïve",
       err="encrypted through R/me", no_out="plain files again")
expect(1, "u66: plain-folder on a folder never set", "plain-folder", cat, "R", "plain",
       err="was not set to be encrypted", no_out="plain files again")
expect(0, "u66: plain-folder me", "plain-folder", cat, "R", "me", out="plain files again")
# U134: a star in a stopped root says it goes nowhere until root-resume.
os.makedirs(os.path.join(base, "place"))
expect(0, "u134: an extra place", "place", cat, os.path.join(base, "place"), "Cloud folder on this PC")
expect(0, "u134: stop the root", "root-stop", cat, "R")
expect(0, "u134: star in a stopped root", "star", cat, "R", "plain", out="root-resume", no_out="next backup")

# U204: a renamed folder's empty file and two files alike are moved, not
# deleted and new; and a folder of many empty files renamed sets off no guard.
base, src, cat, drive = setup("u204", {"Album/.nomedia": "", "Album/a.jpg": "same photo", "Album/b.jpg": "same photo",
                                       "other.txt": "other"})
expect(0, "u204: back up", "backup", cat, drive)
os.rename(os.path.join(src, "Album"), os.path.join(src, "Album 2026"))
o, _ = expect(0, "u204: scan after rename", "scan", cat, "--json")
try:
    j = json.loads(o)
    if j.get("files_deleted") != 0 or j.get("files_new") != 0 or j.get("files_moved") != 3:
        bad("u204: renamed folder: %r" % j)
except ValueError:
    bad("u204: scan --json: %r" % o)
expect(0, "u204: backup copies nothing again", "backup", cat, drive, out="nothing new")
files = {"other%02d.txt" % i: "file %d" % i for i in range(70)}
files.update({"proj/pkg%02d/__init__.py" % i: "" for i in range(30)})
files.update({"proj/pkg%02d/mod.py" % i: "module %d" % i for i in range(0, 30, 3)})
base, src, cat, drive = setup("u204b", files)
expect(0, "u204b: back up", "backup", cat, drive)
os.rename(os.path.join(src, "proj"), os.path.join(src, "project"))
o, _ = expect(0, "u204b: scan after rename", "scan", cat, "--json")
try:
    j = json.loads(o)
    if j.get("files_deleted") != 0 or j.get("files_new") != 0:
        bad("u204b: renamed folder of empty files: %r" % j)
except ValueError:
    bad("u204b: scan --json: %r" % o)
expect(0, "u204b: backup is not stopped", "backup", cat, drive, no_err="many files changed")

# U205: a root set to wait for its disk, renamed while the disk is there.
base, src, cat, drive = setup("u205", {"a.txt": "a"})
expect(0, "u205: wait on", "wait", cat, "R", "on")
expect(0, "u205: back up", "backup", cat, drive)
os.rename(src, os.path.join(base, "R renamed"))
write(os.path.join(base, "R renamed", "new.txt"), "new")
expect(2, "u205: scan after rename", "scan", cat, out="root-move", no_out="waits for", no_err="waits for")
log = open(os.path.join(STATE, "brodalf.log")).read()
if "the disk or share it is on is there" not in log:
    bad("u205: the log does not say the disk is there")
expect(None, "u205: backup", "backup", cat, drive, no_out="waits for its disk", no_err="waits for its disk")
# Unplugged (the folder above gone too): still waits.
expect(0, "u205: root-move", "root-move", cat, "R", os.path.join(base, "R renamed"))
disk = os.path.join(base, "disk")
write(os.path.join(disk, "T", "t.txt"), "t")
expect(0, "u205: add T", "add", cat, os.path.join(disk, "T"))
expect(0, "u205: T waits", "wait", cat, "T", "on")
expect(0, "u205: scan T", "scan", cat)
os.rename(disk, disk + " away")
expect(0, "u205: unplugged waits", "scan", cat, out="waits for")
os.rename(disk + " away", disk)

# U119: a folder inside a stopped root, or holding one, is not added, and no
# root is moved there; the stopped root is named.
base, src, cat, drive = setup("u119", {"Fotos/a.jpg": "a", "b.txt": "b"})
other = os.path.join(base, "Other")
write(os.path.join(other, "c.txt"), "c")
expect(0, "u119: add Other", "add", cat, other)
expect(0, "u119: stop R", "root-stop", cat, "R")
expect(1, "u119: add inside a stopped root", "add", cat, os.path.join(src, "Fotos"), err=["a backup root that is stopped", src])
os.makedirs(os.path.join(src, "Neu"))
expect(1, "u119: root-move into a stopped root", "root-move", cat, "Other", os.path.join(src, "Neu"),
       err="a backup root that is stopped")
# A folder holding a stopped root (and no backup drive: a folder holding a
# drive is refused for that first).
holder = os.path.join(base, "H")
write(os.path.join(holder, "In", "d.txt"), "d")
expect(0, "u119: add In", "add", cat, os.path.join(holder, "In"))
expect(0, "u119: stop In", "root-stop", cat, "In")
expect(1, "u119: add holding a stopped root", "add", cat, holder, err=["a backup root that is stopped", "--take-in"])
expect(0, "u119: R can be resumed", "root-resume", cat, "R")

# U220: a root's folder moved, with a link left in its place.
base, src, cat, drive = setup("u220", {"a.txt": "a"})
expect(0, "u220: back up", "backup", cat, drive)
moved = os.path.join(base, "D", "R")
os.makedirs(os.path.dirname(moved))
os.rename(src, moved)
os.symlink(moved, src)
expect(2, "u220: scan names the link's target", "scan", cat, out=["is a link now, to " + moved, "root-move"])
o, _ = expect(0, "u220: root-move to the link", "root-move", cat, "R", src, out=moved)
expect(0, "u220: scan after", "scan", cat, out="0 new")

# U183: a moved file is found by its old name.
base, src, cat, drive = setup("u183", {"work/b/hist.txt": "history", "work/b/other.txt": "other"})
expect(0, "u183: back up", "backup", cat, drive)
os.makedirs(os.path.join(src, "work/b/sub"))
os.rename(os.path.join(src, "work/b/hist.txt"), os.path.join(src, "work/b/sub/renamed.txt"))
expect(0, "u183: scan", "scan", cat)
expect(0, "u183: versions by the old name", "versions", cat, "R", "work/b/hist.txt",
       out=["v1   current", "it is R/work/b/sub/renamed.txt now"])
expect(0, "u183: search by the old name", "search", cat, "hist", out=["R/work/b/sub/renamed.txt", "from R/work/b/hist.txt"])
expect(1, "u183: restore --path by the old name", "restore", cat, os.path.join(base, "out"), "--path", "R/work/b/hist.txt",
       err="it is R/work/b/sub/renamed.txt now")
os.rename(os.path.join(src, "work/b"), os.path.join(src, "work/c"))
expect(0, "u183: scan after the folder is renamed", "scan", cat)
expect(1, "u183: versions on the old folder", "versions", cat, "R", "work/b", err="it is R/work/c now")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("ok")
