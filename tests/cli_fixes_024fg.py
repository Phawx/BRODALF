#!/usr/bin/env python3
"""Families F and G of the 0.24.0 fix check (restore and recover; the
mass-change guard and deleted files), the command line's side: each block
names the finding (Uxx) it checks.

Run as  cli_fixes_024fg.py <brodalf-cli> <empty work folder> [--fixture=<cli_fixture>] [--hw=<brodalf-cli-hw>] [Uxx ...]
(POSIX only). With U numbers, only those blocks run; without the fixture
tool or the -hw build, the blocks that need them are left out.
"""
import json
import os
import shutil
import sqlite3
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FIXTURE = os.path.abspath(OPTS["fixture"]) if "fixture" in OPTS else None
HW = os.path.abspath(OPTS["hw"]) if "hw" in OPTS else None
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])


def run(*args, env=None, cli=None):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([cli or CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, cli=None, out=None, err=None, no_out=None, no_err=None, any_=None,
           no_any=None):
    rc, o, e = run(*args, env=env, cli=cli)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s%s" % (what, name, w, o, e))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s%s" % (what, name, l, o, e))
    return o, e


def write(path, text, mtime=None):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)
    if mtime is not None:
        os.utime(path, (mtime, mtime))


def read(path):
    with open(path) as f:
        return f.read()


def fill(folder, n, prefix="f", text="contents of %s"):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), text % name)


def change(folder, names_, text="ENCRYPTED %s"):
    for name in names_:
        write(os.path.join(folder, name), text % name)


def names(n, prefix="f"):
    return ["%s%03d.txt" % (prefix, i) for i in range(n)]


def base_of(name):
    b = os.path.join(WORK, name)
    os.makedirs(b)
    return b


def drive(base, db, name, cli=None):
    d = os.path.join(base, name)
    os.makedirs(d)
    expect(0, "%s: drive %s" % (base, name), "drive", db, d, name, cli=cli)
    return d


def files_in(folder):
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            out[os.path.relpath(os.path.join(d, f), folder)] = read(os.path.join(d, f))
    return out


def lose(cat):
    """The database is lost: the file and anything beside it."""
    d = os.path.dirname(cat)
    for n in os.listdir(d):
        if n.startswith(os.path.basename(cat)):
            p = os.path.join(d, n)
            if os.path.isdir(p):
                shutil.rmtree(p)
            else:
                os.remove(p)


def setup(name, files, drives=("Red",), cli=None):
    """A database with one root R holding files (path -> text), scanned, and drives."""
    base = base_of(name)
    src = os.path.join(base, "R")
    os.makedirs(src, exist_ok=True)
    for rel, text in files.items():
        write(os.path.join(src, rel), text)
    cat = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", cat, src, cli=cli)
    expect(0, name + ": scan", "scan", cat, cli=cli)
    return base, src, cat, [drive(base, cat, d, cli=cli) for d in drives]


def damage_copy(drive_dir, rel_name):
    """Spoils the copy of the file named rel_name on a drive folder."""
    for d, _, fs in os.walk(os.path.join(drive_dir, "BRODALF")):
        for f in fs:
            if f == rel_name:
                p = os.path.join(d, f)
                with open(p, "r+b") as fh:
                    data = fh.read()
                    fh.seek(0)
                    fh.write(bytes([data[0] ^ 0xFF]) + data[1:] if data else b"x")
                return p
    bad("no copy of %s on %s" % (rel_name, drive_dir))
    return None


# ---- U28: --before brings back the files deleted in the change too --------
if want("U28"):
    b = base_of("u28")
    r = os.path.join(b, "R")
    fill(r, 60)
    db = os.path.join(b, "c.brodalf")
    expect(0, "U28: new", "new", db, r)
    expect(0, "U28: scan", "scan", db)
    g1 = drive(b, db, "G1")
    drive(b, db, "G2")
    expect(0, "U28: back up", "backup", db, "--plugged")
    # A file deleted long before the change stays left out: a backup went
    # through since (one deleted after the last backup is part of the
    # change: 0.26.0 critique, 11 and 12).
    os.remove(os.path.join(r, "f059.txt"))
    expect(0, "U28: back up after an old deletion", "backup", db, "--plugged", "--scan")
    time.sleep(1.2)
    # The change: 16 rewritten and 10 deleted, as ransomware that writes
    # copies and deletes the originals.
    change(r, names(16))
    for nm in names(26)[16:]:
        os.remove(os.path.join(r, nm))
    expect(0, "U28: scan warns", "scan", db, out="WARNING")
    o, _ = expect(0, "U28: G1 takes the change", "backup", db, "G1", "--accept-changes", out="--before")
    line = [l for l in o.splitlines() if "--before" in l]
    when = line[0].split('--before "')[1].rstrip('"') if line else ""
    os.rename(g1, g1 + "-away")
    want_ = {nm: "contents of %s" % nm for nm in names(59)}
    expect(0, "U28: restore-plan --before counts the deleted ones", "restore-plan", db, "--before", when,
           out="59 files")
    out = os.path.join(b, "out")
    expect(0, "U28: restore --before from G2", "restore", db, out, "--before", when, any_="59 restored")
    got = files_in(out)
    if got != want_:
        bad("U28: restore --before: %d files; missing %r, wrong %r" %
            (len(got), sorted(set(want_) - set(got))[:5], [k for k, v in got.items() if want_.get(k) != v][:5]))

# ---- U111: --changed gives no contents of an earlier, smaller burst -------
if want("U111"):
    b = base_of("u111")
    r = os.path.join(b, "R")
    fill(r, 70)
    db = os.path.join(b, "c.brodalf")
    expect(0, "U111: new", "new", db, r)
    expect(0, "U111: scan", "scan", db)
    drive(b, db, "Green")
    drive(b, db, "Blue")
    expect(0, "U111: back up", "backup", db, "--plugged")
    # An ordinary edit of one file, backed up: the way back keeps it.
    change(r, ["f050.txt"], "MY EDIT %s")
    expect(0, "U111: back up an edit", "backup", db, "Green", "--scan")
    # The first burst stays under the warning and goes to Green.
    change(r, names(14), "FIRST BURST %s")
    expect(0, "U111: scan the first burst", "scan", db, no_out="WARNING")
    expect(0, "U111: Green takes the first burst", "backup", db, "Green")
    # The second hits the first burst's files again, 30 more and the edited
    # one, and deletes one of the first burst's files.
    change(r, names(44) + ["f050.txt"], "SECOND BURST %s")
    os.remove(os.path.join(r, "f013.txt"))
    os.remove(os.path.join(r, "f012.txt"))
    write(os.path.join(r, "f012.txt.locked"), "SECOND BURST f012")
    o, _ = expect(0, "U111: scan warns", "scan", db, out=["WARNING", "--changed"], no_out="Green")
    out = os.path.join(b, "out")
    o, e = expect(None, "U111: restore --changed", "restore", db, out, "--changed",
                  any_=["as they were before an earlier burst", "f000.txt: brought back as it was before"])
    got = files_in(out)
    want_ = {nm: "contents of %s" % nm for nm in names(44)}
    want_["f050.txt"] = "MY EDIT f050.txt"
    for k, v in sorted(want_.items()):
        if got.get(k) != v:
            bad("U111: restore --changed gave %s as %r, not %r\n%s%s" % (k, got.get(k), v, o, e))
    if any("BURST" in t for t in got.values()):
        bad("U111: some contents of a burst came back: %r" % sorted(k for k, t in got.items() if "BURST" in t))
    if "f050.txt: brought back as it was before" in o + e:
        bad("U111: the ordinary edit is named as from before a burst\n" + o + e)

# ---- U40: what an upgraded database restores does not hang on plug order ---
if want("U40") and FIXTURE:
    def u40_setup(name):
        base, src, cat, (red, blue) = setup(name, {"a.txt": "ORIGINAL"}, drives=("Red", "Blue"))
        expect(0, name + ": back up v1", "backup", cat, "--plugged")
        write(os.path.join(src, "a.txt"), "BAD EDIT", mtime=1700000100)
        expect(0, name + ": back up v2", "backup", cat, "--plugged", "--scan")
        # Put back, and only Blue gets the database that says so.
        write(os.path.join(src, "a.txt"), "ORIGINAL", mtime=1700000200)
        expect(0, name + ": back up v1 again to Blue", "backup", cat, "Blue", "--scan")
        write(os.path.join(src, "a.txt"), "NEWER", mtime=1700000300)
        expect(0, name + ": scan v3", "scan", cat)
        if subprocess.run([FIXTURE, "pre-023", cat], env=ENV).returncode != 0:
            bad(name + ": the fixture failed")
        return base, cat, red, blue

    # Both plugged in: Red is read first, Blue's newer copy tells.
    base, cat, red, blue = u40_setup("u40a")
    expect(None, "U40: restore with both", "restore", cat, os.path.join(base, "o"), no_any="is not known")
    if read(os.path.join(base, "o", "a.txt")) != "ORIGINAL":
        bad("U40: with both drives, restored %r" % read(os.path.join(base, "o", "a.txt")))

    # Red alone first: not known, and Blue is named; nothing kept from it.
    base, cat, red, blue = u40_setup("u40b")
    os.rename(blue, blue + "-away")
    expect(None, "U40: restore with Red alone", "restore", cat, os.path.join(base, "o1"), any_="is not known")
    expect(0, "U40: versions with Red alone", "versions", cat, "R", "a.txt",
           out=["is not known", 'drive "Blue" got a newer copy of the database'])
    os.rename(blue + "-away", blue)
    os.rename(red, red + "-away")
    expect(None, "U40: restore with Blue alone after", "restore", cat, os.path.join(base, "o2"), no_any="is not known")
    if read(os.path.join(base, "o2", "a.txt")) != "ORIGINAL":
        bad("U40: Blue after Red restored %r" % read(os.path.join(base, "o2", "a.txt")))
    # Kept now: Red alone gives the same.
    os.rename(red + "-away", red)
    os.rename(blue, blue + "-away")
    expect(None, "U40: restore with Red alone at last", "restore", cat, os.path.join(base, "o3"), no_any="is not known")
    if read(os.path.join(base, "o3", "a.txt")) != "ORIGINAL":
        bad("U40: Red at last restored %r" % read(os.path.join(base, "o3", "a.txt")))

# ---- U29: a file only on a drive marked broken, the drive plugged in --------
if want("U29"):
    base, src, cat, (red,) = setup("u29", {"d/a.txt": "alpha", "d/b.txt": "beta", "gone.txt": "gone"})
    expect(0, "U29: back up", "backup", cat, red)
    expect(0, "U29: mark broken", "drive-lost", cat, "Red", "broken", "--yes")
    os.remove(os.path.join(src, "gone.txt"))
    expect(0, "U29: scan", "scan", cat)
    step = 'only on Red, marked broken: give its folder with --drive if you have it, or mark it found:  brodalf-cli drive-found %s "Red"' % cat
    out = os.path.join(base, "out")
    expect(None, "U29: restore with Red there", "restore", cat, out,
           out=["0 on drives that are not connected", "2 only on drives marked lost or broken", "2 files are " + step])
    expect(None, "U29: tree folder", "tree", cat, out="d/  (0 of 2 available, 2 not backed up)  [on no drive that counts: " + step, no_out="plug in Red")
    expect(0, "U29: deleted", "deleted", cat, out="gone.txt (4 bytes), last seen", no_out="never backed up")
    o, _ = expect(0, "U29: deleted names the step", "deleted", cat, out=step)
    o, _ = expect(0, "U29: deleted --json", "deleted", cat, "--json")
    if json.loads(o)[0].get("only_on_drives_marked_lost_or_broken") != ["Red"]:
        bad("U29: deleted --json does not name Red\n" + o)
    expect(0, "U29: deleted-ack", "deleted-ack", cat, "R", "gone.txt", no_out="never backed up")

# ---- U33: a check after the last backup: recovering the newest copy says to check
if want("U33"):
    base, src, cat, (red, blue) = setup("u33", {"a.txt": "alpha " * 40, "b.txt": "beta " * 40}, drives=("Red", "Blue"))
    expect(0, "U33: back up", "backup", cat, "--plugged")
    damage_copy(red, "a.txt")
    expect(None, "U33: check Red finds it", "check", cat, "Red", any_="damaged")
    lose(cat)
    expect(0, "U33: recover the newest copy", "recover", red, blue, cat,
           any_=["A check of each drive finds them again", 'check %s "Red"' % cat, 'check %s "Blue"' % cat])

# ---- U71: a damaged newest copy is not "never backed up" ---------------------
if want("U71"):
    base, src, cat, (red,) = setup("u71", {"a.txt": "version one", "b.txt": "bee"})
    expect(0, "U71: back up v1", "backup", cat, red)
    write(os.path.join(src, "a.txt"), "version two!")
    expect(0, "U71: back up v2", "backup", cat, red, "--scan")
    # The copies of a.txt's newest contents and of b.txt, wherever they are.
    hits = [os.path.join(d, n) for d, _, ns in os.walk(os.path.join(red, "BRODALF")) for n in ns
            if (n.startswith("a.") or n.startswith("b.")) and n.endswith(".txt")
            and read(os.path.join(d, n)) in ("version two!", "bee")]
    if len(hits) != 2:
        bad("U71: found %r to damage" % hits)
    for h in hits:
        with open(h, "r+b") as f:
            f.write(b"XX")
    write(os.path.join(src, "new.txt"), "never backed up")
    expect(0, "U71: scan the new file", "scan", cat)
    expect(None, "U71: restore finds them damaged", "restore", cat, os.path.join(base, "o1"))
    o, e = expect(None, "U71: restore again", "restore", cat, os.path.join(base, "o2"),
                  out=["1 file came back as an older version: every copy of its newest contents was found damaged or missing",
                       "1 never backed up", "1 with no good copy left"],
                  no_out="newest contents were never backed up")
    if read(os.path.join(base, "o2", "a.txt")) != "version one":
        bad("U71: a.txt is not version one")
    o, _ = expect(None, "U71: restore --json", "restore", cat, os.path.join(base, "o3"), "--json")
    if '"files_older_damaged":1' not in o.replace(" ", ""):
        bad("U71: JSON has no files_older_damaged 1\n" + o)
    expect(None, "U71: restore-plan tells them apart", "restore-plan", cat,
           out="1 with no copy anywhere, 1 with no good copy left")
    o, _ = expect(None, "U71: restore-plan --json", "restore-plan", cat, "--json")
    if '"files_no_good_copy":1' not in o.replace(" ", ""):
        bad("U71: restore-plan JSON has no files_no_good_copy 1\n" + o)

# ---- U112: a destination that is a link into a backup root ------------------
if want("U112"):
    base, src, cat, (red,) = setup("u112", {"a/b/c.txt": "c", "d/e.txt": "e", "f.txt": "f"})
    expect(0, "U112: back up", "backup", cat, red)
    dest3 = os.path.join(base, "dest3")
    os.makedirs(dest3)
    os.symlink(os.path.join(src, "a"), os.path.join(dest3, "inroot"))
    warn = "is in the backup root %s" % src
    expect(None, "U112: restore through a link into the root", "restore", cat, os.path.join(dest3, "inroot"),
           err=warn)
    expect(None, "U112: and into a new folder under it", "restore", cat, os.path.join(dest3, "inroot", "new"),
           err=warn)
    expect(None, "U112: restore-plan --dest through it", "restore-plan", cat, "--dest", os.path.join(dest3, "inroot"),
           err=warn)
    # A link to a drive's BRODALF folder: refused without --yes.
    os.symlink(os.path.join(red, "BRODALF"), os.path.join(dest3, "indrive"))
    expect(1, "U112: restore through a link into a drive", "restore", cat, os.path.join(dest3, "indrive"),
           err="among the copies")
    # A link inside the destination: the plan says the restore leaves it alone.
    dest4 = os.path.join(base, "dest4")
    os.makedirs(dest4)
    os.makedirs(os.path.join(base, "elsewhere"))
    os.symlink(os.path.join(base, "elsewhere"), os.path.join(dest4, "d"))
    o, _ = expect(0, "U112: restore-plan --dest with a link inside", "restore-plan", cat, "--dest", dest4,
                  out="1 of them would be left alone: on the way to where it goes, a folder is a link")
    o, _ = expect(0, "U112: restore-plan --dest --json", "restore-plan", cat, "--dest", dest4, "--json")
    if json.loads(o).get("files_link") != 1:
        bad("U112: JSON files_link\n" + o)
    expect(None, "U112: restore leaves it alone", "restore", cat, dest4, out="1 file was left alone")
    if os.listdir(os.path.join(base, "elsewhere")):
        bad("U112: something was written through the link")

# ---- U113: deleted marks a drive that failed the drive test -----------------
if want("U113") and HW:
    T = {"BRODALF_TEST_FREE": "262144"}
    base, src, cat, (dog, alder) = setup("u113", {"p%d.jpg" % i: "pic %d " % i * 30 for i in range(3)},
                                         drives=("Dogwood", "Alder"), cli=HW)
    expect(0, "U113: back up to Dogwood", "backup", cat, dog, cli=HW)
    expect(0, "U113: back up to Alder", "backup", cat, alder, cli=HW)
    expect(None, "U113: test write", "drive-test", cat, "Dogwood", "write", "--yes", "--anyway", env=T, cli=HW)
    tdirs = [os.path.join(dog, "BRODALF", n) for n in os.listdir(os.path.join(dog, "BRODALF")) if n.endswith("-drive-test")]
    if not tdirs:
        bad("U113: no test data written")
    else:
        tf = sorted(os.listdir(tdirs[0]))[0]
        with open(os.path.join(tdirs[0], tf), "r+b") as f:
            f.write(b"\0" * 4096)
        expect(None, "U113: test read fails", "drive-test", cat, "Dogwood", "read", env=T, cli=HW, any_="fail")
        os.remove(os.path.join(src, "p1.jpg"))
        expect(0, "U113: scan", "scan", cat, cli=HW)
        expect(0, "U113: deleted", "deleted", cat, cli=HW, out="Dogwood (failed the drive test)")
        o, _ = expect(0, "U113: deleted --json", "deleted", cat, "--json", cli=HW)
        if json.loads(o)[0].get("failed_drive_test") != ["Dogwood"]:
            bad("U113: deleted --json does not mark Dogwood\n" + o)


# ---- U129: a folder where a file must go, a file where a folder must go -----
if want("U129"):
    base, src, cat, (red,) = setup("u129", {"a/x.txt": "x", "b.txt": "bee", "c.txt": "sea"})
    expect(0, "U129: back up", "backup", cat, red)
    dest = os.path.join(base, "dest")
    write(os.path.join(dest, "a"), "a file where the folder a goes")
    os.makedirs(os.path.join(dest, "b.txt", "inside"))
    o, _ = expect(0, "U129: restore-plan --dest", "restore-plan", cat, "--dest", dest,
                  out=["a file is where a folder must go", "1 of them has another file (or a folder) where it goes"])
    o, _ = expect(None, "U129: restore", "restore", cat, dest,
                  out=["b.txt: a folder is there", "1 file was left alone because"],
                  any_="is a file where a folder must go", no_out="there is 0 bytes")
    if read(os.path.join(dest, "c.txt")) != "sea":
        bad("U129: c.txt was not restored")
    o, _ = expect(None, "U129: restore --json", "restore", cat, dest, "--json")
    try:
        rows = [c for c in json.loads(o).get("conflicts", []) if c.get("path", "").endswith("b.txt")]
        if not rows or rows[0].get("there_is_folder") is not True:
            bad("U129: JSON does not say a folder is there\n" + o)
    except ValueError:
        bad("U129: restore --json is not JSON\n" + o)


# ---- U226: a folder of copies renamed by hand ------------------------------
if want("U226"):
    base, src, cat, (red,) = setup("u226", {"a.txt": "alpha"})
    expect(0, "U226: back up", "backup", cat, red)
    (dbid,) = [n for n in os.listdir(os.path.join(red, "BRODALF")) if len(n) == 36]
    folder = os.path.join(red, "BRODALF", dbid)
    rename_note = "Rename the folder to\n  %s" % folder
    for i, name in enumerate(("old-backup", dbid + ".old")):
        os.rename(folder, os.path.join(red, "BRODALF", name))
        lose(cat)
        expect(0, "U226: recover --id from %s" % name, "recover", red, cat, "--id", dbid,
               any_=["database %s:" % dbid, rename_note], no_any=["not plugged in: \"Red\"", "database %s:" % name])
        o, _ = expect(0, "U226: recover --json from %s" % name, "recover", red, cat + ".j", "--id", dbid, "--json")
        try:
            rj = json.loads(o).get("renamed_folder") or {}
            if rj.get("drive") != "Red" or rj.get("name_it") != folder:
                bad("U226: JSON renamed_folder from %s\n%s" % (name, o))
        except ValueError:
            bad("U226: recover --json is not JSON\n" + o)
        lose(cat + ".j")
        if name == "old-backup":
            lose(cat)
            expect(0, "U226: recover without --id from old-backup", "recover", red, cat,
                   any_="database %s:" % dbid, no_any="database old-backup")
        os.rename(os.path.join(red, "BRODALF", name), folder)
    # Its drive ID file gone too: the list of newest copies still names the id.
    os.rename(folder, os.path.join(red, "BRODALF", "kept"))
    os.remove(os.path.join(red, "BRODALF", "kept", "BRODALF.media"))
    lose(cat)
    expect(0, "U226: recover --id with no drive ID file", "recover", red, cat, "--id", dbid, any_="database %s:" % dbid)


# ---- U63: deleted-ack of a folder moved away marks the files under it --------
if want("U63"):
    base, src, cat, (red,) = setup("u63", {"photos/p1.txt": "p1", "photos/p2.txt": "p2", "photos/sub/s.txt": "s",
                                          "docs/d1.txt": "d1", "docs/d2.txt": "d2"})
    expect(0, "U63: back up", "backup", cat, red)
    shutil.move(os.path.join(src, "photos"), os.path.join(base, "away"))
    os.remove(os.path.join(src, "docs", "d1.txt"))
    expect(0, "U63: scan", "scan", cat)
    o, _ = expect(0, "U63: ack the folder moved away", "deleted-ack", cat, "R", "photos", "--json")
    if json.loads(o).get("marked") != 3:
        bad("U63: marked count\n" + o)
    o, _ = expect(0, "U63: deleted --json", "deleted", cat, "--json")
    seen = dict((d["path"], d.get("seen")) for d in json.loads(o))
    for f in ("photos/p1.txt", "photos/p2.txt", "photos/sub/s.txt"):
        if seen.get(f) is not True:
            bad("U63: %s not marked as seen\n%s" % (f, o))
    if seen.get("docs/d1.txt") is not False:
        bad("U63: docs/d1.txt marked too\n" + o)
    expect(0, "U63: only the one in docs is new", "deleted", cat, "--new", out="docs/d1.txt", no_out="photos/")
    # A folder still there: the deleted file in it.
    expect(0, "U63: ack a folder still there", "deleted-ack", cat, "R", "docs")
    expect(0, "U63: none new now", "deleted", cat, "--new", out="no newly deleted files")


# ---- U142: a file left out by a skip rule is not shown as deleted -----------
if want("U142"):
    base, src, cat, (red,) = setup("u142", {"img3.jpg": "three", "keep.txt": "k", "raw/r1.txt": "r1", "gone.txt": "g"})
    expect(0, "U142: back up", "backup", cat, red)
    expect(0, "U142: rule for a file", "skip", cat, "--root", "R", "--add", "img3.jpg")
    expect(0, "U142: rule for a folder", "skip", cat, "--root", "R", "--add", "/raw/")
    os.remove(os.path.join(src, "gone.txt"))
    expect(None, "U142: scan", "scan", cat)
    left = "[left out by a skip rule: still in its folder, no longer backed up]"
    o, _ = expect(0, "U142: tree", "tree", cat)
    for line in o.splitlines():
        for name in ("img3.jpg", "raw/", "r1.txt"):
            if (" %s  " % name) in line and left not in line:
                bad("U142: tree line for %s: %r" % (name, line))
        if "gone.txt" in line and "[deleted" not in line:
            bad("U142: tree line for the deleted file: %r" % line)
    o, _ = expect(0, "U142: tree --json", "tree", cat, "--json")

    def walk(items):
        for it in items:
            yield it
            for c in walk(it.get("children", [])):
                yield c
    byname = dict((it["name"], it) for it in walk(json.loads(o)[0]["children"]))
    for name in ("img3.jpg", "raw", "r1.txt"):
        if byname.get(name, {}).get("left_out") is not True:
            bad("U142: tree --json %s lacks left_out\n%s" % (name, o))
    if byname.get("gone.txt", {}).get("left_out"):
        bad("U142: tree --json marks the deleted file left out")
    expect(0, "U142: search", "search", cat, "img3", out=left)
    o, _ = expect(0, "U142: search --json", "search", cat, "img3", "--json")
    if not json.loads(o) or json.loads(o)[0].get("left_out") is not True:
        bad("U142: search --json lacks left_out\n" + o)
    expect(0, "U142: search for the deleted one", "search", cat, "gone", out="[deleted", no_out="left out")


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
