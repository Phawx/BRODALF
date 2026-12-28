#!/usr/bin/env python3
"""Second round of the fixes for the 0.26.0 critique, helper h, command line.
Each block is named by the round's number.

h1   a wiped disk set up as a new drive: its old copies stop counting, the old
     drive is said once with drive-lost, not with a command that is refused,
     and need and backup --plugged end with 0 when no file is short.
h2   a drive suspect for another reason and then wiped is said wiped; no
     revision is saved for each look; what it was suspect for holds again
     when it turns up.
h3   drive-lost counts no copy on a wiped drive as one left.
h5   nothing waits for a wiped drive: tree, search, versions, restore-plan,
     restore, deleted, preview and pending.
h6   need gives one piece of advice for a wiped drive.
h7   at-risk --root counts what a drive held back would help in that root.
h8   a folder that could not be opened is not "available" in tree.
h9   the note about another line's copy names that file, and does not call an
     older one newer.
h10  which copies need an earlier passphrase goes by the key in each.

Run as  cli_fixes_026h.py <brodalf-cli-hw> <empty work folder> [hN ...]
(POSIX only). brodalf-cli-hw is the command line with tests/hw_hook.c:
BRODALF_TEST_HW gives each folder a disk of its own.
"""
import glob
import json
import os
import shlex
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(a.lower() for a in sys.argv[3:] if not a.startswith("--"))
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
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW",
          "BRODALF_TEST_SPACE", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}     # folder -> "model|serial|bytes|volume serial|disk now": a disk of its own
SPACE = {}  # folder -> size in bytes: a small disk


def run(*args, env=None):
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    if SPACE:
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % kv for kv in SPACE.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env)
    if code is not None and (rc not in code if isinstance(code, tuple) else rc != code):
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


def fill(folder, n, prefix="f", size=None):
    for i in range(n):
        name = "%s%03d.txt" % (prefix, i)
        write(os.path.join(folder, name), ("contents of %s " % name) * (size // 20 + 1) if size else "contents of %s" % name)


def disk(folder, tag):
    """folder becomes a disk of its own (its own serial)."""
    HW[folder] = "Disk|S-%s|1000000000|V-%s|%s" % (tag, tag, tag)


def setup(tag, drives=(), n=6, size=None):
    """A database over a root of n files, with drives (folders, each a
    disk of its own) set up; returns (base, root, db, {name: folder})."""
    b = os.path.join(WORK, tag)
    r = os.path.join(b, "R")
    os.makedirs(r)
    disk(r, tag + "R")
    fill(r, n, size=size)
    db = os.path.join(b, "c.brodalf")
    expect(0, "%s: new" % tag, "new", db, r)
    ds = {}
    for name in drives:
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, tag + name)
        expect(0, "%s: drive %s" % (tag, name), "drive", db, d, name)
        ds[name] = d
    return b, r, db, ds


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def wipe(d):
    shutil.rmtree(os.path.join(d, "BRODALF"))


def need(what, db, code, **want_):
    o, e = expect(code, what, "need", db, "--json")
    j = json.loads(o)
    for k, v in want_.items():
        if j.get(k) != v:
            bad("%s: need %s is %r, not %r" % (what, k, j.get(k), v))
    return j


def copies(drive):
    return sorted(glob.glob(os.path.join(drive, "BRODALF", "*", "catalog-r*.brodalf")))


# ---- h1
if want("h1"):
    for known in (1, 0):  # found wiped by a command before, or only as the disk is set up
        b, r, db, d = setup("h1%d" % known, ("A", "B"))
        expect(0, "h1: backup", "backup", db, "A", "B", "--scan")
        wipe(d["B"])
        if known:
            need("h1: wiped", db, 2, drives_wiped=1, files_at_risk=6)
        expect(0, "h1: set up new", "drive", db, d["B"], "Fresh", "--new", "--yes", no_any="on the same disk as")
        need("h1: its old copies do not count", db, 2, files_at_risk=6, drives_wiped=0, drives_wiped_set_up_new=1)
        expect(0, "h1: back up to it", "backup", db, "Fresh")
        o, e = expect(0, "h1: need", "need", db, any_=["its disk is your drive \"Fresh\" now", "drive-lost %s B lost" % db],
                      no_any=["--wiped", "on the same disk as"])
        if (o + e).count("Fresh") != 1:
            bad("h1: said more than once\n" + o + e)
        expect(0, "h1: backup --plugged", "backup", db, "--plugged", no_any="--wiped")
        expect(0, "h1: status", "status", db, any_="drive-lost", no_any="--wiped")
        expect(0, "h1: mark it lost", "drive-lost", db, "B", "lost", "--yes")
        expect(0, "h1: need after that", "need", db, no_any=["B", "Fresh"])
    # Another drive of yours plugged in at its place is not its disk: still to look at.
    b, r, db, d = setup("h1o", ("A", "B", "C"))
    expect(0, "h1: backup", "backup", db, "A", "B", "C", "--scan")
    wipe(d["B"])
    need("h1: wiped", db, 0, drives_wiped=1)  # A and C have every file: none is short
    expect(0, "h1: a command that keeps what it sees", "check", db, "A")
    away = d["B"] + "-disk"
    os.rename(d["B"], away)
    os.rename(d["C"], d["B"])
    disk(d["B"], "h1oC")
    expect(0, "h1: another drive there", "need", db, any_=['"C" is at that place now', "<its folder> --wiped B"],
           no_any="%s --wiped" % d["B"])

# ---- h2
if want("h2"):
    b, r, db, d = setup("h2", ("A", "B"))
    expect(0, "h2: backup", "backup", db, "A", "B", "--scan")
    old = d["A"] + "-old"
    shutil.copytree(d["A"], old)
    time.sleep(1.1)
    fill(r, 4, "g")
    expect(0, "h2: more", "backup", db, "A", "B", "--scan")
    shutil.rmtree(d["A"])
    shutil.copytree(old, d["A"], copy_function=shutil.copy2)
    expect(2, "h2: an older image", "need", db, any_="is it an older copy of the drive")
    wipe(d["A"])
    expect(2, "h2: then wiped", "need", db, any_=['"A" looks wiped', "set the wiped drive up again"], no_any=["check", "still count"])
    before = os.stat(db).st_mtime_ns
    for i in range(2):
        run("need", db)
    if os.stat(db).st_mtime_ns != before:
        bad("h2: need saves the database again each time")
    shutil.rmtree(d["A"])
    os.rename(old, d["A"])
    expect(2, "h2: back, suspect as before", "need", db, any_="Its copies do not count until a check", no_any="looks wiped")
    # A disk that says nothing of itself: maybe wiped, and its copies did not count before.
    b, r, db, _ = setup("h2n")
    a = os.path.join(b, "A")
    os.makedirs(a)
    HW[a] = "Disk||0||A"
    expect(0, "h2: drive", "drive", db, a, "A")
    expect(0, "h2: backup", "backup", db, "A", "--scan")
    shutil.copytree(a, a + "-old")
    time.sleep(1.1)
    fill(r, 4, "g")
    expect(0, "h2: more", "backup", db, "A", "--scan")
    shutil.rmtree(a)
    os.rename(a + "-old", a)
    run("scan", db)
    # Its copies do not count, so the backup does not end as if all were well.
    expect(2, "h2: an older image, seen by a backup", "backup", db, "A", any_="the copies on this drive do not count")
    wipe(a)
    expect(2, "h2: maybe wiped", "need", db, any_="Its copies do not count now", no_any="Its copies still count")

# ---- h3
if want("h3"):
    b, r, db, d = setup("h3", ("A", "B"))
    expect(0, "h3: backup", "backup", db, "A", "B", "--scan")
    wipe(d["B"])
    run("need", db)
    expect(1, "h3: ask", "drive-lost", db, "A", "lost", any_="6 of them have no copy that counts on any other drive")
    o, _ = expect(0, "h3: json", "drive-lost", db, "A", "lost", "--yes", "--json")
    if json.loads(o).get("files_no_copy") != 6:
        bad("h3: files_no_copy: " + o)

# ---- h5, h6
if want("h5") or want("h6"):
    b, r, db, d = setup("h5", ("A", "B"))
    expect(0, "h5: backup", "backup", db, "A", "B", "--scan")
    write(os.path.join(r, "onlyB.txt"), "b")
    write(os.path.join(r, "del.txt"), "d")
    write(os.path.join(r, "f001.txt"), "v2")
    expect(0, "h5: more to B", "backup", db, "B", "--scan")
    os.remove(os.path.join(r, "del.txt"))
    expect(0, "h5: scan", "scan", db)
    wipe(d["B"])
    o, e = expect(2, "h6: need", "need", db, out=["backup %s \"A\"" % db, "only the wiped drive can take"], no_any="set up")
    if (o + e).lower().count("set it up again") != 2 or "drive more" in o:
        bad("h6: two pieces of advice\n" + o + e)
    gone = "only on B, which looks wiped"
    expect(0, "h5: tree", "tree", db, out=gone, no_any="plug in B")
    expect(0, "h5: tree --json", "tree", db, "--json", out='"on_wiped_drive":"B"', no_out='"plug_in":"B"')
    expect(0, "h5: search", "search", db, "onlyB", out=gone)
    expect(0, "h5: versions", "versions", db, "R/onlyB.txt", out="on B (ok, offline, not read back yet, drive looks wiped)")
    expect(0, "h5: deleted", "deleted", db, out=gone)
    expect(2, "h5: restore-plan", "restore-plan", db, out=[gone, "1 of them comes back only as an older version", "or found wiped"],
           no_out="2. B")
    expect(2, "h5: restore", "restore", db, os.path.join(b, "out"),
           out=["0 on drives that are not connected", "1 only on drives marked lost or broken, or found wiped"], no_out="other drives")
    expect(0, "h5: preview", "preview", db, "B", out="looks wiped", no_out="up to date")
    expect(0, "h5: pending", "pending", db, "B", out="looks wiped")
    expect(1, "h5: set up that disk", "drive", db, d["B"], "New", err="they do not count any more", no_err="still count")
    expect(2, "h5: at-risk", "at-risk", db, out="2 with no copy at all")

# ---- h7
if want("h7"):
    b, r, db, d = setup("h7", ("A", "B"))
    q = os.path.join(b, "Q")
    fill(q, 3, "q")
    disk(q, "h7R")
    expect(0, "h7: add", "add", db, q)
    expect(0, "h7: backup", "backup", db, "A", "B", "--scan")
    disk(d["B"], "h7other")
    write(os.path.join(q, "new.txt"), "n")
    run("scan", db)
    run("need", db)
    expect(2, "h7: one root", "at-risk", db, "--root", "Q", out=["4 of 4 files", '"B" would help 4 files'])
    o, _ = expect(2, "h7: json", "at-risk", db, "--root", "Q", "--json")
    if [x["files"] for x in json.loads(o).get("drives_held", [])] != [4]:
        bad("h7: drives_held: " + o)

# ---- h8 (a folder without permission needs a user other than root)
if want("h8"):
    b, r, db, d = setup("h8", ("A",))
    write(os.path.join(r, "in", "a.txt"), "a")
    expect(0, "h8: backup", "backup", db, "A", "--scan")
    write(os.path.join(r, "new", "z.txt"), "z")
    user = {"user": 65534, "group": 65534, "extra_groups": []} if os.geteuid() == 0 else {}
    if user:
        subprocess.check_call(["chown", "-R", "65534:65534", b, STATE, ENV["TMPDIR"], ENV["HOME"]])
    for f in ("in", "new"):
        os.chmod(os.path.join(r, f), 0)
    e = dict(ENV)
    e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    p = subprocess.run([CLI, "scan", db], cwd=b, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True, **user)
    for f in ("in", "new"):
        os.chmod(os.path.join(r, f), 0o755)
    if user:
        subprocess.check_call(["chown", "-R", "0:0", b, STATE, ENV["TMPDIR"], ENV["HOME"]])
    if "cannot read" not in p.stdout + p.stderr:
        print("h8: skipped, the folders could be read all the same: %s%s" % (p.stdout, p.stderr))
    else:
        expect(0, "h8: tree", "tree", db, no_out=["(0 of 0 available)", "(1 of 1 available)"],
               out=["2 folders could not be opened", "new/  (could not be opened at the last scan: nothing in it is backed up)",
                    "in/  (could not be opened at the last scan; of the 1 file known from before, 1 available)"])
        o, _ = expect(0, "h8: json", "tree", db, "--json")
        for n in json.loads(o)[0]["children"]:
            if n["folder"] and (not n.get("could_not_be_opened") or n["state"] == "available"):
                bad("h8: json: %r" % n)
        expect(0, "h8: search", "search", db, "new", no_out="[available]")

# ---- h9, h10
P1, P2 = "first-pass-1", "second-pass-2"


def forked(tag, encrypt):
    """Kilo has an early copy, Lima later ones; the database is recovered
    from Kilo: Lima holds the line left behind, with higher numbers."""
    b, r, db, _ = setup(tag)
    env = {}
    if encrypt:
        expect(0, tag + ": passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": P1})
        env = {"BRODALF_PASSPHRASE": P1}
    ds = {}
    for n in ("Kilo", "Lima"):
        ds[n] = os.path.join(b, n)
        os.makedirs(ds[n])
        disk(ds[n], tag + n)
        expect(0, tag + ": drive", "drive", db, ds[n], n, *(["--encrypt"] if encrypt == 1 else []), env=env)
    expect(0, tag + ": both", "backup", db, "Kilo", "Lima", "--scan", env=env)
    for i in range(3):
        write(os.path.join(r, "mid%d.txt" % i), "mid")
        expect(0, tag + ": Lima", "backup", db, "Lima", "--scan", env=env)
    for p in glob.glob(db + "*"):
        os.remove(p)
    unplug(ds["Lima"])
    expect(0, tag + ": recover from Kilo", "recover", ds["Kilo"], db, env=env)
    return b, r, db, ds["Kilo"], ds["Lima"], env


if want("h9"):
    b, r, db, kilo, lima, _ = forked("h9", 0)
    time.sleep(5.2)  # past the leeway for a drive's coarse file times
    write(os.path.join(r, "after.txt"), "after")
    expect(0, "h9: the new line goes on", "backup", db, "Kilo", "--scan")
    plug(lima)
    # What only the other copy knows is brought in, whatever was put there
    # since; no other database is opened for it.
    for what in ("h9: note", "h9: note after a backup there"):
        o, e = expect(0, what, "drives", db, any_="brodalf-cli take-in ", no_any=["has a newer copy", "brodalf-cli recover "])
        line = [l for l in (o + e).splitlines() if "brodalf-cli take-in " in l]
        words = shlex.split(line[0][line[0].index("brodalf-cli take-in "):]) if line else []
        if words[2:] != [db, "Lima"]:
            bad("%s: the command: %r\n%s%s" % (what, words, o, e))
        expect(0, "h9: a backup there", "backup", db, "Lima", "--scan")
    expect(0, "h9: run it", *words[1:])
    o, _ = expect(None, "h9: it is known", "search", db, "mid2")
    if "Lima" not in o:
        bad("h9: the backups of the other copy are not known\n" + o)
    expect(0, "h9: nothing more to say", "drives", db, no_any="take-in")
    # Encrypted, with the passphrase not given: not called newer either.
    b, r, db, kilo, lima, env = forked("h9e", 1)
    time.sleep(5.2)
    write(os.path.join(r, "after.txt"), "after")
    expect(0, "h9: encrypted, on", "backup", db, "Kilo", "--scan", env=env)
    plug(lima)
    expect(None, "h9: encrypted", "drives", db, env=env, any_="that was used apart from this one", no_any="has a newer copy")

if want("h10"):
    for enc in (1, 0):  # sealed copies, and plain ones that hold the wrapped key all the same
        t = "h10%d" % enc
        b, r, db, kilo, lima, env = forked(t, 1 if enc else 2)
        time.sleep(2.6)  # past the leeway for a drive's coarse file times
        plug(lima)
        n = len(copies(lima))
        o, _ = expect(0, t + ": new passphrase", "passphrase", db, env={"BRODALF_PASSPHRASE": P1, "BRODALF_NEW_PASSPHRASE": P2})
        if "Lima: %d copies" % n not in o:
            bad("%s: not all %d copies on Lima counted\n%s" % (t, n, o))
        o, _ = expect(0, t + ": drives", "drives", db, "--json", env={"BRODALF_PASSPHRASE": P2})
        got = {m["label"]: m["database_copies_old_passphrase"] for m in json.loads(o)}
        if got != {"Kilo": 2, "Lima": n}:
            bad("%s: old passphrase %r, not Kilo 2, Lima %d" % (t, got, n))
    # Lima takes no new copy: its newest, whatever its number, needs the earlier one.
    b, r, db, kilo, lima, env = forked("h10c", 1)
    expect(0, "h10: Lima away", "passphrase", db, env={"BRODALF_PASSPHRASE": P1, "BRODALF_NEW_PASSPHRASE": P2})
    plug(lima)
    folder = os.path.dirname(copies(lima)[-1])
    if os.geteuid() == 0 and subprocess.call(["chattr", "+i", folder], stderr=subprocess.DEVNULL) != 0:
        print("h10: the last part skipped (chattr)")
    else:
        os.geteuid() and os.chmod(folder, 0o555)
        o, _ = expect(2, "h10: recovery-key", "recovery-key", db, "--yes", "--json", env={"BRODALF_PASSPHRASE": P2})
        if os.geteuid() == 0:
            subprocess.call(["chattr", "-i", folder])
        else:
            os.chmod(folder, 0o755)
        if [x["drive"] for x in json.loads(o).get("drives_open_with_earlier_passphrase", [])] != ["Lima"]:
            bad("h10: drives_open_with_earlier_passphrase: " + o)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all good")
