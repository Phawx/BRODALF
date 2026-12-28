#!/usr/bin/env python3
"""Family G of the 0.23.0 full pass (the mass-change guard and deleted
files), the command line's side: each block names the finding (Uxx) it
checks.

Run as  cli_critique_023g.py <brodalf-cli> <empty work folder> [Uxx ...]
(POSIX only; the U numbers run only those blocks).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = sys.argv[3:]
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
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])


def run(*args, env=None, stdin=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL if stdin is None else None,
                       input=stdin, capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and rc != code and not (isinstance(code, tuple) and rc in code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def read(path):
    with open(path) as f:
        return f.read()


def want(block):
    return not ONLY or block in ONLY


def fill(folder, n, prefix="f", text="contents of %s"):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), text % name)


def change(folder, names, text="ENCRYPTED %s"):
    for name in names:
        write(os.path.join(folder, name), text % name)


def names(n, prefix="f"):
    return ["%s%03d.txt" % (prefix, i) for i in range(n)]


def base_of(name):
    b = os.path.join(WORK, name)
    os.makedirs(b)
    return b


def drive(base, db, name):
    d = os.path.join(base, name)
    os.makedirs(d)
    expect(0, "%s: drive %s" % (base, name), "drive", db, d, name)
    return d


def copies_under(d, root):
    """Files of root's copies on drive folder d, relative to the root's folder there."""
    found = []
    for dirpath, _, files in os.walk(os.path.join(d, "BRODALF")):
        parts = os.path.relpath(dirpath, os.path.join(d, "BRODALF")).split(os.sep)
        if len(parts) >= 2 and parts[1] == root and ".versions" not in parts:
            found += [f for f in files]
    return found


# U162: a drive that holds none of the changed files takes no copy of them
# without --accept-changes, and the change is still found after it.
if want("U162"):
    b = base_of("u162")
    r1, r2 = os.path.join(b, "R1"), os.path.join(b, "R2")
    fill(r1, 100)
    fill(r2, 60, "g")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u162: new", "new", db, r1, r2)
    expect(0, "u162: scan", "scan", db)
    x = drive(b, db, "X")
    expect(0, "u162: back up X", "backup", db, "X")
    y = drive(b, db, "Y")
    expect(0, "u162: stop R1", "root-stop", db, "R1")
    expect(0, "u162: back up Y with R2 only", "backup", db, "Y")
    expect(0, "u162: resume R1", "root-resume", db, "R1")
    if copies_under(y, "R1"):
        bad("u162: Y holds R1 files before the change")
    change(r1, names(30))
    expect(0, "u162: scan sees the change", "scan", db, out="WARNING")
    expect(5, "u162: backup --plugged refuses every drive", "backup", db, "--plugged")
    if copies_under(y, "R1"):
        bad("u162: the changed files went to Y without --accept-changes: %s" % copies_under(y, "R1")[:5])
    expect(0, "u162: second scan still warns", "scan", db, out="WARNING")
    expect(5, "u162: second backup still refuses", "backup", db, "--plugged", any_="WARNING")
    expect(5, "u162: X alone refused", "backup", db, "X")
    # Accepted: backed up everywhere, and no longer held back.
    expect(0, "u162: accepted", "backup", db, "--plugged", "--accept-changes")
    expect(0, "u162: after accepting, no warning", "scan", db, no_out="WARNING")

# U117: the guard counts each root on its own too, and remembers.
if want("U117"):
    b = base_of("u117")
    ra, rb = os.path.join(b, "A"), os.path.join(b, "B")
    fill(ra, 200)
    fill(rb, 60, "g")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u117: new", "new", db, ra, rb)
    expect(0, "u117: scan", "scan", db)
    drive(b, db, "Red")
    expect(0, "u117: back up", "backup", db, "Red")
    change(ra, names(200))
    change(rb, names(30, "g"))
    expect(0, "u117: scan warns", "scan", db, out="WARNING")
    expect(5, "u117: backup refused", "backup", db, "Red")
    fill(ra, 200)  # A put back as it was
    expect(0, "u117: scan after A is put right still warns", "scan", db, out="WARNING")
    expect(5, "u117: backup still asks about B's 30 files", "backup", db, "Red")

# U107: every drive held back, an extra place taking a starred file: exit 5.
if want("U107"):
    b = base_of("u107")
    r = os.path.join(b, "R")
    fill(os.path.join(r, "star"), 55, "s")
    fill(r, 100)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u107: new", "new", db, r)
    expect(0, "u107: scan", "scan", db)
    expect(0, "u107: star", "star", db, "R", "star")
    drive(b, db, "D1")
    drive(b, db, "D2")
    place = os.path.join(b, "place")
    os.makedirs(place)
    expect(0, "u107: place", "place", db, place, "Cloud folder")
    expect(0, "u107: back up", "backup", db, "--plugged")
    change(r, names(60))
    write(os.path.join(r, "star", "new.txt"), "a new starred file")
    expect(None, "u107: scan", "scan", db)
    expect(5, "u107: backup --plugged", "backup", db, "--plugged", no_any="The other drives are backed up")

# U163: a deleted file whose last version has no copy, but an older one has.
if want("U163"):
    b = base_of("u163")
    r = os.path.join(b, "R")
    write(os.path.join(r, "s.txt"), "S one")
    write(os.path.join(r, "keep.txt"), "keep")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u163: new", "new", db, r)
    expect(0, "u163: scan", "scan", db)
    drive(b, db, "B2")
    expect(0, "u163: back up", "backup", db, "B2")
    write(os.path.join(r, "s.txt"), "S two, never backed up")
    expect(0, "u163: scan the change", "scan", db)
    os.remove(os.path.join(r, "s.txt"))
    expect(0, "u163: scan the delete", "scan", db)
    expect(0, "u163: deleted names B2", "deleted", db, out=["an older version is on B2"],
           no_out="on no drive")
    rc, o, e = run("deleted", db, "--json")
    try:
        row = json.loads(o)[0]
        if row.get("older_version_drives") != ["B2"]:
            bad("u163: --json older_version_drives: %r" % row)
    except (ValueError, IndexError) as ex:
        bad("u163: deleted --json: %s %r" % (ex, o))

# U180: deleted files never backed up: no restore offered, and the ack
# does not speak of drives holding them.
if want("U180"):
    b = base_of("u180")
    r = os.path.join(b, "R")
    write(os.path.join(r, "keep.txt"), "keep")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u180: new", "new", db, r)
    expect(0, "u180: scan", "scan", db)
    drive(b, db, "Red")
    expect(0, "u180: back up", "backup", db, "Red")
    write(os.path.join(r, "x.locked"), "never backed up")
    expect(0, "u180: scan", "scan", db)
    os.remove(os.path.join(r, "x.locked"))
    expect(0, "u180: scan the delete", "scan", db)
    expect(0, "u180: deleted suggests no restore", "deleted", db, out="deleted-forget", no_out="restore --deleted")
    # One that nothing can bring back is named, and the exit code says so: it
    # was left out without a word before.
    expect(2, "u180: restore --deleted: nothing to restore", "restore", db, os.path.join(b, "out"), "--deleted",
           out=["x.locked was never backed up", "1 never backed up"])
    expect(0, "u180: ack", "deleted-ack", db, "--all", no_out="with the drives that hold them")

# U26: every forget asks first; --all takes no other words.
if want("U26"):
    b = base_of("u26")
    r = os.path.join(b, "R")
    write(os.path.join(r, "a.txt"), "aaa")
    write(os.path.join(r, "b.txt"), "bbb")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u26: new", "new", db, r)
    expect(0, "u26: scan", "scan", db)
    drive(b, db, "Red")
    expect(0, "u26: back up", "backup", db, "Red")
    os.remove(os.path.join(r, "a.txt"))
    expect(0, "u26: scan", "scan", db)
    expect(1, "u26: forget without --yes and no terminal", "deleted-forget", db, "R", "a.txt",
           err=["Stop tracking the deleted file R/a.txt", "--yes"])
    out = os.path.join(b, "out")
    expect(0, "u26: still restorable", "restore", db, out, "--deleted")
    if not os.path.exists(os.path.join(out, "a.txt")):
        bad("u26: a.txt was not restored after the refused forget")
    expect(1, "u26: --all with a file", "deleted-forget", db, "--all", "x", "--yes")
    expect(0, "u26: still listed", "deleted", db, out="R/a.txt")
    expect(0, "u26: forget with --yes", "deleted-forget", db, "R", "a.txt", "--yes", out="stopped tracking 1")

# U132: deleted-forget on a folder that is still there forgets the deleted
# files under it.
if want("U132"):
    b = base_of("u132")
    r = os.path.join(b, "Novel")
    write(os.path.join(r, "chapters", "ch06.md"), "six")
    write(os.path.join(r, "chapters", "ch07.md"), "seven")
    write(os.path.join(r, "notes.md"), "notes")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u132: new", "new", db, r)
    expect(0, "u132: scan", "scan", db)
    os.remove(os.path.join(r, "chapters", "ch07.md"))
    os.remove(os.path.join(r, "notes.md"))
    expect(0, "u132: scan", "scan", db)
    expect(0, "u132: forget under a live folder", "deleted-forget", db, "Novel", "chapters", "--yes",
           out="stopped tracking 1 deleted file")
    o, _ = expect(0, "u132: notes still listed", "deleted", db, out="Novel/notes.md", no_out="ch07")
    expect(1, "u132: a folder with nothing deleted", "deleted-forget", db, "Novel", "chapters", "--yes",
           err="holds no deleted files")

def files_in(folder):
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            out[os.path.relpath(os.path.join(d, f), folder)] = read(os.path.join(d, f))
    return out


# U27: the printed command restores only the changed or deleted files.
if want("U27"):
    for kind in ("deleted", "changed"):
        b = base_of("u27-" + kind)
        r = os.path.join(b, "R")
        fill(r, 60)
        db = os.path.join(b, "c.brodalf")
        expect(0, "u27: new", "new", db, r)
        expect(0, "u27: scan", "scan", db)
        drive(b, db, "Red")
        expect(0, "u27: back up", "backup", db, "Red")
        if kind == "deleted":
            for nm in names(20):
                os.remove(os.path.join(r, nm))
        else:
            change(r, names(20))
        o, _ = expect(0, "u27: scan warns (%s)" % kind, "scan", db, out=["WARNING", "--changed"], no_out="--drive")
        out = os.path.join(b, "out")
        expect(0, "u27: restore --changed (%s)" % kind, "restore", db, out, "--changed")
        got = files_in(out)
        want_ = {nm: "contents of %s" % nm for nm in names(20)}
        if got != want_:
            bad("u27: %s: restore --changed brought back %d files, not the 20 changed: %r" % (kind, len(got), sorted(got)[:5]))

# U111: the warning names no drive holding an earlier burst, and its command
# brings back none of that burst's contents.
if want("U111"):
    b = base_of("u111")
    r = os.path.join(b, "R")
    fill(r, 70)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u111: new", "new", db, r)
    expect(0, "u111: scan", "scan", db)
    drive(b, db, "Green")
    drive(b, db, "Blue")
    expect(0, "u111: back up", "backup", db, "--plugged")
    change(r, names(14), "FIRST BURST %s")
    expect(0, "u111: scan the first burst", "scan", db, no_out="WARNING")
    expect(0, "u111: Green takes the first burst", "backup", db, "Green")
    change(r, names(44)[14:], "SECOND BURST %s")
    o, _ = expect(0, "u111: scan warns", "scan", db, out=["WARNING", "--changed"], no_out="Green")
    out = os.path.join(b, "out")
    expect(None, "u111: restore --changed", "restore", db, out, "--changed")
    got = files_in(out)
    # The first burst's files come back too, as they were before it
    # (critique 0.25.0, 6).
    if sorted(got) != sorted(names(44)) or any("BURST" in t for t in got.values()):
        bad("u111: restore --changed: %r" % {k: v for k, v in list(got.items())[:5]})

# U28: after a change accepted on one drive, --before brings every file
# back as it was before it, from the other drive.
if want("U28"):
    import time
    b = base_of("u28")
    r = os.path.join(b, "R")
    fill(r, 60)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u28: new", "new", db, r)
    expect(0, "u28: scan", "scan", db)
    g1 = drive(b, db, "G1")
    drive(b, db, "G2")
    expect(0, "u28: back up", "backup", db, "--plugged")
    time.sleep(1.2)
    change(r, names(16))
    expect(0, "u28: scan warns", "scan", db, out="WARNING")
    o, _ = expect(0, "u28: G1 takes the change", "backup", db, "G1", "--accept-changes", out="--before")
    line = [l for l in o.splitlines() if '--before "' in l]
    when = line[0].split('--before "')[1].rstrip('"') if line else ""
    os.rename(g1, g1 + "-away")
    out = os.path.join(b, "out")
    expect(0, "u28: restore --before from G2", "restore", db, out, "--before", when)
    got = files_in(out)
    if got != {nm: "contents of %s" % nm for nm in names(60)}:
        bad("u28: restore --before: %d files, wrong ones: %r" %
            (len(got), [k for k, v in got.items() if v != "contents of %s" % k][:5]))
    expect(1, "u28: not a time", "restore", db, out, "--before", "yesterday")
    expect(1, "u28: one choice at a time", "restore", db, out, "--before", when, "--deleted")

# U63: after a mass deletion the hint names deleted-ack, and after it no
# drive stops.
if want("U63"):
    b = base_of("u63")
    r = os.path.join(b, "R")
    fill(r, 60)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u63: new", "new", db, r)
    expect(0, "u63: scan", "scan", db)
    drive(b, db, "D1")
    drive(b, db, "D2")
    expect(0, "u63: back up", "backup", db, "--plugged")
    for nm in names(30):
        os.remove(os.path.join(r, nm))
    expect(0, "u63: scan warns", "scan", db, out=["WARNING", "deleted-ack"])
    expect(5, "u63: backup refused", "backup", db, "--plugged", err="deleted-ack")
    expect(0, "u63: deleted-ack", "deleted-ack", db, "--all")
    expect(0, "u63: no drive stops after it", "backup", db, "--plugged", no_any="many files changed")

# U131: recover scans, and says what it found and many files changed at once.
if want("U131"):
    b = base_of("u131")
    r = os.path.join(b, "R")
    fill(r, 60)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u131: new", "new", db, r)
    expect(0, "u131: scan", "scan", db)
    d = drive(b, db, "Red")
    expect(0, "u131: back up", "backup", db, "Red")
    change(r, names(20))
    db2 = os.path.join(b, "again.brodalf")
    expect(0, "u131: recover", "recover", d, db2,
           out=["20 changed", "WARNING: 20 of the 60 files", "brodalf-cli changed %s" % db2, "--changed"])

# U228: need names the change held back before its backup command.
if want("U228"):
    b = base_of("u228")
    # The files on another disk than the drives, or no drive counts and need
    # names none: /dev/shm where it is its own file system.
    shm = "/dev/shm" if os.path.isdir("/dev/shm") and os.stat("/dev/shm").st_dev != os.stat(b).st_dev else None
    import tempfile
    r = os.path.join(tempfile.mkdtemp(prefix="brodalf-023g-", dir=shm), "R") if shm else os.path.join(b, "R")
    fill(r, 53)
    db = os.path.join(b, "c.brodalf")
    expect(0, "u228: new", "new", db, r)
    expect(0, "u228: scan", "scan", db)
    drive(b, db, "Main")
    expect(0, "u228: back up", "backup", db, "Main")
    drive(b, db, "Spare")
    change(r, names(20))
    expect(0, "u228: scan", "scan", db, out="WARNING")
    o, _ = expect(None, "u228: need", "need", db,
                  out=["20 of the 53 files your drives hold changed", "brodalf-cli changed %s" % db, "--accept-changes"])
    expect(None, "u228: need --json", "need", db, "--json", out='"mass_change":true')
    cmd = [l.strip() for l in o.splitlines() if l.strip().startswith("brodalf-cli backup")]
    if not cmd:
        bad("u228: need prints no backup command\n%s" % o)
    else:
        args = cmd[0].split()[1:]
        expect(0, "u228: the command as printed", *[a.strip('"') for a in args])
    if shm:
        shutil.rmtree(os.path.dirname(r), ignore_errors=True)

# U75: a deleted file back with an older version's contents is not "back as
# it was".
if want("U75"):
    b = base_of("u75")
    r = os.path.join(b, "R")
    fill(r, 3)
    db = os.path.join(b, "c.brodalf")
    a = os.path.join(r, "a.txt")
    expect(0, "u75: new", "new", db, r)
    for v in ("v1", "v2", "v3"):
        write(a, v)
        expect(0, "u75: scan " + v, "scan", db)
    os.remove(a)
    expect(0, "u75: scan the deletion", "scan", db, out="1 file was deleted")
    write(a, "v2")
    expect(0, "u75: back with v2", "scan", db, out="back with the contents of an older version", no_out="back as it was")
    os.remove(a)
    expect(0, "u75: deleted again", "scan", db)
    write(a, "v2")
    expect(0, "u75: back as it was", "scan", db, out="1 deleted file is back as it was", no_out="older version")

# U142: a file a skip rule leaves out is not called deleted.
if want("U142"):
    import csv
    b = base_of("u142")
    r = os.path.join(b, "R")
    fill(r, 3)
    write(os.path.join(r, "pic.jpg"), "a picture")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u142: new", "new", db, r)
    expect(0, "u142: scan", "scan", db)
    drive(b, db, "Red")
    expect(0, "u142: back up", "backup", db, "Red")
    expect(0, "u142: leave it out", "skip", db, "--add", "/pic.jpg")
    expect(0, "u142: scan", "scan", db, out="left out by a skip rule", no_out="1 file was deleted")
    o, _ = expect(0, "u142: deleted", "deleted", db, out=["R/pic.jpg", "left out by a skip rule", "take the rule away"],
                  no_out="restore --deleted")
    o, _ = expect(0, "u142: deleted --json", "deleted", db, "--json", out='"left_out":true')
    out = os.path.join(b, "files.csv")
    expect(0, "u142: export", "export", db, out)
    with open(out, encoding="utf-8-sig") as f:
        rows = {row["File"]: row for row in csv.DictReader(f)}
    got = rows.get("pic.jpg", {}).get("Deleted from the folder", "")
    if not got.startswith("no"):
        bad("u142: the CSV says %r under Deleted from the folder for a left-out file" % got)

# U219: a file made again where a forgotten one was is backed up beside the
# forgotten copy, which is not called unknown.
if want("U219"):
    b = base_of("u219")
    r = os.path.join(b, "R")
    fill(r, 3)
    x = os.path.join(r, "d", "gone.txt")
    write(x, "the old gone")
    db = os.path.join(b, "c.brodalf")
    expect(0, "u219: new", "new", db, r)
    expect(0, "u219: scan", "scan", db)
    drive(b, db, "Red")
    expect(0, "u219: back up", "backup", db, "Red")
    os.remove(x)
    expect(0, "u219: scan", "scan", db)
    expect(0, "u219: forget", "deleted-forget", db, "R", "d/gone.txt", "--yes")
    write(x, "a new gone")
    o, e = expect(0, "u219: back up the new one", "backup", db, "Red", "--scan",
                  no_any=["does not know", "not BRODALF's"], any_="a file you stopped tracking")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
