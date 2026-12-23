#!/usr/bin/env python3
"""The command line's side of group P of the 0.24.0 fix check: a waiting
root whose folder above it was renamed (U205), a star that matches nothing
(U164), a file's earlier names (U183), a stopped root's files in the counts
(U148), a recovery sheet's leftover temp files (U208).

Run as  cli_fixes_024p.py <brodalf-cli> <brodalf-cli-hw> <empty work folder>
        [--kill=<libkill_at_rename.so>] [Uxx ...]
(POSIX only). With U numbers, only those blocks run; without the kill
library, the blocks that need it are left out. brodalf-cli-hw makes the
folders in BRODALF_TEST_VOLUMES disks of their own (tests/hw_hook.c).
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
KILL = ([os.path.abspath(a.split("=", 1)[1]) for a in sys.argv[4:] if a.startswith("--kill=")] or [None])[0]
ONLY = set(a.upper() for a in sys.argv[4:] if not a.startswith("--"))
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
          "BRODALF_TEST_VOLUMES", "LD_PRELOAD"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"))
os.makedirs(ENV["TMPDIR"])
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}


def run(*args, env=None, hw=False):
    e = dict(ENV)
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=False, out=None, err=None, no_out=None, no_err=None, any_=None,
           no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
    for want_, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want_] if isinstance(want_, str) else (want_ or [])):
            if w not in got:
                bad("%s: %s lacks %r\n%s" % (what, name, w, got))
    for lack, got, name in ((no_out, o, "stdout"), (no_err, e, "stderr"), (no_any, o + e, "output")):
        for l in ([lack] if isinstance(lack, str) else (lack or [])):
            if l in got:
                bad("%s: %s has %r\n%s" % (what, name, l, got))
    return o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def read(path):
    with open(path) as f:
        return f.read()


# ---- U205: a waiting root whose folder, or one above it, is renamed --------
# share is a disk of its own (BRODALF_TEST_VOLUMES): while it is there, a
# root on it that cannot be found was renamed or moved, however far up.
if want("U205"):
    for depth, rel in ((1, "Work/Proj"), (2, "Dept/Work/Proj")):
        name = "u205-%d" % depth
        base = os.path.join(WORK, name)
        share = os.path.join(base, "share")
        root = os.path.join(share, rel)
        write(os.path.join(root, "a.txt"), "a")
        write(os.path.join(share, "other.txt"), "the share holds more")
        red = os.path.join(base, "Red")
        os.makedirs(red)
        cat = os.path.join(base, "c.brodalf")
        V = {"BRODALF_TEST_VOLUMES": share}
        expect(0, name + ": new", "new", cat, root, env=V, hw=True)
        expect(0, name + ": drive", "drive", cat, red, "Red", env=V, hw=True)
        expect(0, name + ": wait on", "wait", cat, "Proj", "on", env=V, hw=True)
        expect(0, name + ": backup", "backup", cat, red, "--scan", env=V, hw=True)
        # Work renamed (the folder above the root, or two above it), the disk
        # still there, a file added.
        work = os.path.join(share, os.path.dirname(rel) if depth == 1 else "Dept/Work")
        os.rename(work, work + "-old")
        moved = root.replace(work, work + "-old")
        write(os.path.join(moved, "new.txt"), "new")
        expect(2, name + ": scan", "scan", cat, env=V, hw=True, out="root-move",
               no_any="waits for its disk")
        expect(2, name + ": backup --plugged --scan", "backup", cat, "--plugged", "--scan", env=V, hw=True,
               any_="its folder cannot be found", no_any="waits for its disk")
        expect(0, name + ": status", "status", cat, env=V, hw=True,
               out=["Proj", "cannot be found, though the disk or share it is on is there", "root-move"])
        o, _ = expect(0, name + ": roots", "roots", cat, env=V, hw=True,
                      out=["its disk or share is there", "root-move"], no_out="waits for its disk")
        o, _ = expect(0, name + ": roots --json", "roots", cat, "--json", env=V, hw=True)
        try:
            if not json.loads(o)[0].get("disk_there"):
                bad(name + ": roots --json has no disk_there\n" + o)
        except (ValueError, IndexError):
            bad(name + ": roots --json: " + o)
        # The way out: root-move, and the new file is backed up.
        expect(0, name + ": root-move", "root-move", cat, "Proj", moved, env=V, hw=True)
        o, e = expect(0, name + ": backup after root-move", "backup", cat, red, "--scan", env=V, hw=True)
        if not glob.glob(os.path.join(red, "**", "new.txt"), recursive=True):
            bad(name + ": new.txt is not on the drive after root-move\n" + o + e)
        # Unplugged: the disk's folder gone as a whole, or left as an empty
        # mount point. The root waits quietly.
        os.rename(share, share + "-away")
        expect(0, name + ": unplugged, scan", "scan", cat, env=V, hw=True, out="waits for its disk")
        expect(0, name + ": unplugged, status", "status", cat, env=V, hw=True, no_out="cannot be found")
        expect(0, name + ": unplugged, backup", "backup", cat, "--plugged", "--scan", env=V, hw=True,
               any_="waits for its disk", no_any="cannot be found")
        os.makedirs(share)
        expect(0, name + ": empty mount point, scan", "scan", cat, env=V, hw=True, out="waits for its disk")
        os.rmdir(share)
        os.rename(share + "-away", share)
        expect(0, name + ": plugged in again", "scan", cat, env=V, hw=True, no_any="waits for its disk")
    # A root that is the disk's own top, unplugged: waits.
    base = os.path.join(WORK, "u205-top")
    disk = os.path.join(base, "disk")
    write(os.path.join(disk, "t.txt"), "t")
    cat = os.path.join(base, "c.brodalf")
    V = {"BRODALF_TEST_VOLUMES": disk}
    expect(0, "u205-top: new", "new", cat, disk, env=V, hw=True)
    expect(0, "u205-top: wait on", "wait", cat, "disk", "on", env=V, hw=True)
    expect(0, "u205-top: scan", "scan", cat, env=V, hw=True)
    os.rename(disk, disk + "-away")
    expect(0, "u205-top: unplugged waits", "scan", cat, env=V, hw=True, out="waits for its disk")


# ---- U164: a star that matches nothing, in places and the backup -----------
if want("U164"):
    base = os.path.join(WORK, "u164")
    src = os.path.join(base, "R")
    write(os.path.join(src, "Taxes", "t.txt"), "t")
    write(os.path.join(src, "Taxes", "t2.txt"), "t2")
    write(os.path.join(src, "other.txt"), "o")
    place = os.path.join(base, "place")
    os.makedirs(place)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "U164: new", "new", cat, src)
    expect(0, "U164: scan", "scan", cat)
    expect(0, "U164: star", "star", cat, "R", "Taxes")
    expect(0, "U164: place", "place", cat, place, "Cloud folder on this PC")
    expect(0, "U164: backup to the place", "backup", cat, place)
    expect(0, "U164: places, all there", "places", cat, out="2 of 2 starred files", no_out="not here")
    # Its files moved to two folders: no one place for the star to follow.
    for f, d in (("t.txt", "A"), ("t2.txt", "B")):
        os.makedirs(os.path.join(src, d))
        os.rename(os.path.join(src, "Taxes", f), os.path.join(src, d, f))
    os.rmdir(os.path.join(src, "Taxes"))
    expect(2, "U164: scan", "scan", cat, out="R/Taxes is starred, but nothing is there now")
    expect(0, "U164: places names the lost star", "places", cat,
           out=["not here: R/Taxes is starred, but nothing is there now", "star", "unstar"])
    o, _ = expect(0, "U164: places --json", "places", cat, "--json")
    try:
        if json.loads(o)[0].get("stars_lost") != [{"root": "R", "path": "Taxes"}]:
            bad("U164: places --json stars_lost: " + o)
    except (ValueError, IndexError):
        bad("U164: places --json: " + o)
    expect(2, "U164: backup to the place names it", "backup", cat, place,
           any_="R/Taxes is starred, but nothing is there now")
    expect(2, "U164: backup --scan to the place names it", "backup", cat, place, "--scan",
           any_="R/Taxes is starred, but nothing is there now")
    # A backup to a drive is not about stars.
    red = os.path.join(base, "Red")
    os.makedirs(red)
    expect(0, "U164: drive", "drive", cat, red, "Red")
    expect(0, "U164: backup to a drive", "backup", cat, red, no_any="is starred")
    # Starred where they are now and the old star taken off: nothing said.
    expect(0, "U164: star A", "star", cat, "R", "A")
    expect(0, "U164: unstar Taxes", "unstar", cat, "R", "Taxes")
    expect(0, "U164: places after", "places", cat, no_out="not here")
    expect(0, "U164: backup after", "backup", cat, place, no_any="is starred, but")

    # A star set aside by a root-move down (outside the root now, kept to
    # come back if the root is moved back up) is not a lost star.
    b_b = os.path.join(WORK, "u164b")
    s_b = os.path.join(b_b, "R")
    write(os.path.join(s_b, "Keep", "k.txt"), "k")
    write(os.path.join(s_b, "Out", "o.txt"), "o")
    p_b = os.path.join(b_b, "place")
    os.makedirs(p_b)
    c_b = os.path.join(b_b, "c.brodalf")
    expect(0, "U164b: new", "new", c_b, s_b)
    expect(0, "U164b: scan", "scan", c_b)
    expect(0, "U164b: star Out", "star", c_b, "R", "Out")
    expect(0, "U164b: place", "place", c_b, p_b, "Cloud folder on this PC")
    expect(0, "U164b: backup", "backup", c_b, p_b)
    expect(0, "U164b: root-move down", "root-move", c_b, "R", os.path.join(s_b, "Keep"))
    expect(None, "U164b: scan", "scan", c_b)
    expect(0, "U164b: places", "places", c_b, no_out=["not here", "../Out"])
    o, _ = expect(0, "U164b: places --json", "places", c_b, "--json")
    try:
        if json.loads(o)[0].get("stars_lost"):
            bad("U164b: a set-aside star is listed as lost: " + o)
    except (ValueError, IndexError):
        bad("U164b: places --json: " + o)
    expect(None, "U164b: backup", "backup", c_b, p_b, no_any="is starred, but")
    # A starred folder renamed: the star follows it, nothing is lost.
    os.rename(os.path.join(src, "A"), os.path.join(src, "A-2025"))
    expect(0, "U164: scan after a rename", "scan", cat, no_out="nothing is there now")
    expect(0, "U164: places after a rename", "places", cat, no_out="not here")


# ---- U183: a file keeps every earlier name, not only the last ---------------
if want("U183"):
    base = os.path.join(WORK, "u183")
    src = os.path.join(base, "R")
    write(os.path.join(src, "work", "b", "hist.txt"), "one")
    write(os.path.join(src, "other.txt"), "other")
    red = os.path.join(base, "Red")
    os.makedirs(red)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "U183: new", "new", cat, src)
    expect(0, "U183: drive", "drive", cat, red, "Red")
    expect(0, "U183: backup", "backup", cat, red, "--scan")
    write(os.path.join(src, "work", "b", "hist.txt"), "version2")
    expect(0, "U183: backup v2", "backup", cat, red, "--scan")
    names = ["work/b/hist.txt", "work/b/sub/renamed.txt", "work/final.txt", "archive/2026/final-v.txt"]
    for i in range(1, len(names)):
        a_, b_ = os.path.join(src, names[i - 1]), os.path.join(src, names[i])
        os.makedirs(os.path.dirname(b_), exist_ok=True)
        os.rename(a_, b_)
        expect(0, "U183: scan after move %d" % i, "scan", cat, out="moved or renamed")
    now = "R/" + names[-1]
    for old in names[:-1]:
        expect(0, "U183: versions by " + old, "versions", cat, "R", old,
               out=["was moved or renamed on", "it is %s now" % now, "v2"], no_any="not in the database")
        stem = os.path.splitext(os.path.basename(old))[0]
        if stem in names[-1]:
            continue  # its name now matches too
        expect(0, "U183: search " + stem, "search", cat, stem,
               out=[now, "moved or renamed from R/" + old], no_out="nothing matches")
    expect(1, "U183: restore-plan --path by the first name", "restore-plan", cat, "--path", "R/" + names[0],
           err="it is %s now" % now)
    expect(1, "U183: restore --path by the first name", "restore", cat, os.path.join(base, "out"), "--path",
           "R/" + names[0], err="it is %s now" % now)
    # Moved back to its first name: found there, and the others still lead to it.
    os.rename(os.path.join(src, names[-1]), os.path.join(src, names[0]))
    expect(0, "U183: scan after the move back", "scan", cat, out="moved or renamed")
    expect(0, "U183: versions at its first name", "versions", cat, "R", names[0], no_any="was moved or renamed")
    expect(0, "U183: versions by a middle name", "versions", cat, "R", names[2],
           out="it is R/%s now" % names[0])
    o, _ = expect(0, "U183: search final", "search", cat, "final", out="R/" + names[0])
    # However often it was renamed, every name it had finds it: the database
    # keeps how each file was after every scan.
    cur = os.path.join(src, names[0])
    for i in range(40):
        nxt = os.path.join(src, "work", "n%02d.txt" % i)
        os.rename(cur, nxt)
        cur = nxt
        expect(0, "U183: scan after rename %d" % i, "scan", cat)
    expect(0, "U183: versions by its first earlier name after many", "versions", cat, "R", names[1],
           out="it is R/work/n39.txt now")
    expect(0, "U183: versions by a recent name", "versions", cat, "R", "work/n30.txt", out="it is R/work/n39.txt now")
    expect(0, "U183: versions by a name from long ago", "versions", cat, "R", "work/n02.txt", out="it is R/work/n39.txt now")


if want("U148"):
    # A stopped root's files leave the counts: status says so, by name and
    # count, with the command that backs it up again.
    base = os.path.join(WORK, "u148")
    main, alt = os.path.join(base, "Main"), os.path.join(base, "Alt")
    for i in range(3):
        write(os.path.join(main, "m%d.txt" % i), "main %d" % i)
    for i in range(40):
        write(os.path.join(alt, "a%02d.txt" % i), "alt %d" % i)
    red = os.path.join(base, "Red")
    os.makedirs(red)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "U148: new", "new", cat, main)
    expect(0, "U148: add", "add", cat, alt)
    expect(0, "U148: drive", "drive", cat, red, "Red")
    expect(0, "U148: backup", "backup", cat, red, "--scan")
    expect(0, "U148: status before", "status", cat, no_out="is stopped")
    expect(0, "U148: stop", "root-stop", cat, "Alt")
    expect(0, "U148: status names the stopped root", "status", cat,
           out=["backup root Alt (%s) is stopped: its 40 files are no longer backed up and not in the counts" % alt,
                "root-resume %s Alt" % cat])
    expect(None, "U148: need names it too", "need", cat, out=["backup root Alt", "is stopped: its 40 files"])
    expect(0, "U148: resume", "root-resume", cat, "Alt")
    expect(0, "U148: status after resume", "status", cat, no_out="is stopped")


if want("U208") and KILL:
    # A sheet cut short before its rename leaves its temporary file, holding
    # the key that works. A sheet made later under another name removes it;
    # one inside a backup root is never backed up, and the scan names it. A
    # leftover holding another key stays (an earlier key may open older
    # database copies), as does the only sheet of a key not yet saved.
    import re
    KEY_RE = re.compile(r"([2-9A-Z]{5}(?:-[2-9A-Z]{5}){5})")

    def keys_in(path):
        with open(path) as f:
            return KEY_RE.findall(f.read())

    def killed(what, at, *args, env=None, when="before"):
        e = dict(env or {})
        e.update(LD_PRELOAD=KILL, KILL_AT_RENAME=at, KILL_AT_RENAME_WHEN=when, KILL_AT_RENAME_SKIP="0")
        if when == "flush":
            e.pop("KILL_AT_RENAME")
            e["KILL_AT_FLUSH"] = at
        rc, o, er = run(*args, env=e)
        if rc != -9:
            bad("%s: not killed (exit %d)\n%s%s" % (what, rc, o, er))

    def tmps(path):
        return glob.glob(path + "*brodalf-tmp")

    def opens_with(cat, key):
        return run("status", cat, "--recovery-key", env={"BRODALF_RECOVERY_KEY": key})[0] == 0

    base = os.path.join(WORK, "u208")
    src = os.path.join(base, "R")
    for i in range(3):
        write(os.path.join(src, "docs", "f%d.txt" % i), "file %d" % i)
    red = os.path.join(base, "Red")
    os.makedirs(red)
    sheets = os.path.join(base, "sheets")
    os.makedirs(sheets)
    cat = os.path.join(base, "c.brodalf")
    expect(0, "U208: new", "new", cat, src)
    expect(0, "U208: passphrase", "passphrase", cat, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "U208: encrypt-database", "encrypt-database", cat, "on", env=P)
    expect(0, "U208: drive", "drive", cat, red, "Red", env=P)
    first = os.path.join(sheets, "first.html")
    expect(0, "U208: a key", "recovery-key", cat, "--sheet", first, env=P)
    k1 = keys_in(first)[0]
    # Cut short beside a sheet outside the roots, and inside a root.
    s7 = os.path.join(sheets, "key7.html")
    killed("U208: sheet killed before its rename", "key7.html", "sheet", cat, s7, env=P)
    inroot = os.path.join(src, "docs", "in.html")
    killed("U208: sheet into the root killed", "in.html", "sheet", cat, inroot, "--key-in-backups", env=P)
    if not tmps(s7) or not tmps(inroot):
        bad("U208: the kills left no temporary sheet (the test does not test)")
    elif keys_in(tmps(s7)[0]) != [k1]:
        bad("U208: the temporary sheet does not hold the key that works")
    expect(None, "U208: backup --scan", "backup", cat, "Red", "--scan", env=P,
           any_=["in.html.brodalf-tmp is a recovery sheet that a write cut short left under a temporary name",
                 "so it is not backed up"])
    on_drive = [p for p in glob.glob(os.path.join(red, "**", "*"), recursive=True) if "in.html" in p]
    if on_drive:
        bad("U208: the root's leftover sheet went to the drive: %r" % on_drive)
    expect(None, "U208: search finds no leftover", "search", cat, "in.html", env=P, no_out="brodalf-tmp")
    # A sheet under another name removes both.
    other = os.path.join(sheets, "other.html")
    expect(0, "U208: sheet to another name", "sheet", cat, other, env=P)
    if tmps(s7) or tmps(inroot):
        bad("U208: leftovers stay after a sheet to another name: %r" % (tmps(s7) + tmps(inroot)))
    if keys_in(other) != [k1]:
        bad("U208: the new sheet does not hold the key")
    # A leftover holding an earlier key stays after a new key's sheet.
    s8 = os.path.join(sheets, "key8.html")
    killed("U208: sheet with the first key killed", "key8.html", "sheet", cat, s8, env=P)
    second = os.path.join(sheets, "second.html")
    expect(0, "U208: a new key", "recovery-key", cat, "--sheet", second, "--yes", env=P)
    k2 = keys_in(second)[0]
    if not tmps(s8):
        bad("U208: a leftover holding an earlier key was removed")
    # The new key's sheet cut short after the save: the only sheet of the key
    # that works. A new key's run cut before its save does not remove it; a
    # sheet with that key, under another name, does.
    s9 = os.path.join(sheets, "third.html")
    killed("U208: new key killed before its sheet takes its name", "third.html", "recovery-key", cat, "--sheet", s9, "--yes", env=P)
    left9 = tmps(s9)
    k3 = keys_in(left9[0])[0] if left9 else None
    if not k3 or not opens_with(cat, k3):
        bad("U208: no leftover sheet with the saved key (the test does not test)")
    s10 = os.path.join(sheets, "fourth.html")
    killed("U208: another new key killed before it is the database's", os.path.basename(cat) + "-wal", "recovery-key", cat,
           "--sheet", s10, "--yes", env=P, when="flush")
    if not tmps(s9):
        bad("U208: the only sheet of the saved key was removed by a run cut before its save")
    fifth = os.path.join(sheets, "fifth.html")
    expect(0, "U208: sheet again with the saved key", "sheet", cat, fifth, env=P)
    if keys_in(fifth) != [k3]:
        bad("U208: the sheet made again does not hold the saved key (the test does not test)")
    elif tmps(s9):
        bad("U208: the leftover of the saved key stays after a sheet with it: %r" % tmps(s9))
    if not tmps(s8):
        bad("U208: the earlier key's leftover was removed")


if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
