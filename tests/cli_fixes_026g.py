#!/usr/bin/env python3
"""Helper g of the second fix round for 0.26.0: what reviewers found in the
fixes themselves. A full disk at a file's last bytes, left-out names with a
wildcard, slow scans and backups, a clock that was ahead, what restore
--changed brings back, files no scan could read, and the drive test. Each
block is named g1 to g15.

Run as  cli_fixes_026g.py <brodalf-cli-hw> <empty work folder>
        [--fail=<fail_io.so>] [gN ...]
(POSIX only). With names, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c.
"""
import json
import os
import re
import shlex
import shutil
import sqlite3
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
FAIL = next((os.path.abspath(a[7:]) for a in sys.argv[3:] if a.startswith("--fail=")), None)
ONLY = set(a for a in sys.argv[3:] if not a.startswith("--"))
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


def js(what, code, *args, **kw):
    o, _ = expect(code, what, *args, "--json", **kw)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: no JSON\n%s" % (what, o))
        return None


def setup(tag, roots=("R",), drives=("One", "Two"), copies=None):
    """A database over the folders roots (three files each) with drives,
    each a disk of its own; returns (base, db, {root: folder})."""
    b = os.path.join(WORK, tag)
    os.makedirs(b)
    db = os.path.join(b, "c.brodalf")
    rs = {}
    for r in roots:
        rs[r] = os.path.join(b, r)
        os.makedirs(rs[r])
        disk(rs[r], tag + "pc")
        fill(rs[r], 3, prefix=r)
    expect(0, "%s: new" % tag, "new", db, *rs.values())
    if copies:
        expect(0, "%s: goal" % tag, "target", db, str(copies))
    for d in drives:
        f = os.path.join(b, d)
        os.makedirs(f)
        disk(f, tag + d)
        expect(0, "%s: set up %s" % (tag, d), "drive", db, f, d)
    return b, db, rs


def held(folder, end=""):
    """Every file under folder whose name ends so: {path in it: contents}."""
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            if f.endswith(end):
                p = os.path.join(d, f)
                with open(p, "rb") as h:
                    out[os.path.relpath(p, folder)] = h.read()
    return out


# ---- g1: a full disk seen only as a file's last bytes leave the buffer --------------------------------
if want("g1") and FAIL:
    b, db, rs = setup("g1", copies=1)
    r = rs["R"]
    shutil.rmtree(r)
    for i in range(12):
        write(os.path.join(r, "f%02d.txt" % i), ("%02d" % i) * 1500)
    write(os.path.join(r, "big", "b.bin"), "z" * 100000)
    one, two = os.path.join(b, "One"), os.path.join(b, "Two")
    expect(0, "g1: scan", "scan", db)
    room = sum(os.path.getsize(os.path.join(d, f)) for d, _, fs in os.walk(two) for f in fs) + 15000
    full = {"LD_PRELOAD": FAIL, "FULL_LATE": "1"}
    o, e = expect(2, "g1: a backup to a drive that fills up", "backup", db, "Two",
                  env=dict(full, FULL_DIR=two, FULL_BYTES=str(room)), any_="is full")
    for p, t in held(two, ".txt").items():
        if "/R/" in p and len(t) != 3000:
            bad("g1: %s on the drive has %d of 3000 bytes\n%s" % (p, len(t), o))
    expect(0, "g1: the copies that count are whole", "check", db, two, out="0 damaged, 0 missing")
    expect(0, "g1: back up all", "backup", db, "One")
    out = os.path.join(b, "out")
    os.makedirs(out)
    o, e = expect(1, "g1: a restore to a disk that fills up", "restore", db, out,
                  env=dict(full, FULL_DIR=out, FULL_BYTES="10000"), any_="disk is full")
    got = held(out)
    if not got or any(len(t) != 3000 for t in got.values()) or " %d restored" % len(got) not in o:
        bad("g1: restored: %r\n%s" % ({p: len(t) for p, t in got.items()}, o))
    ver = os.path.join(b, "ver")
    os.makedirs(ver)
    expect(1, "g1: one version to a disk that fills up", "restore-version", db, "R", "big/b.bin", "1", ver,
           env=dict(full, FULL_DIR=ver, FULL_BYTES="99000"), out="0 restored", any_="full")
    if held(ver):
        bad("g1: a cut file was left: %r" % {p: len(t) for p, t in held(ver).items()})

# ---- g2: a left-out file's second name, and names with a wildcard ----------------------------------------
if want("g2"):
    for case, root_list in (("own", True), ("every", False)):
        b, db, rs = setup("g2" + case, drives=("One",), copies=1)
        r, one = rs["R"], os.path.join(b, "One")
        add = lambda *l: expect(0, "g2: skip", "skip", db, *(["--root", "R"] if root_list else []),
                                *[x for n in l for x in ("--add", n)])
        write(os.path.join(r, "thesis.wip"), "my thesis")
        write(os.path.join(r, "film.new"), "a film")
        write(os.path.join(r, "Work.wip", "in.txt"), "in a folder")
        write(os.path.join(r, "key.txt"), "secret key")
        write(os.path.join(r, "Private", "p.txt"), "private")
        add("*.wip", "f?lm.*", "/key.txt", "Private/")
        expect(0, "g2: back up", "backup", db, "One", "--scan")
        os.rename(os.path.join(r, "thesis.wip"), os.path.join(r, "thesis.docx"))
        os.rename(os.path.join(r, "film.new"), os.path.join(r, "movie.mp4"))
        os.rename(os.path.join(r, "Work.wip"), os.path.join(r, "Work"))
        os.link(os.path.join(r, "key.txt"), os.path.join(r, "linked.txt"))
        t = "g2 (%s)" % case
        expect(0, t + ": files with their real name", "backup", db, "One", "--scan", no_any="left out still")
        got = {os.path.basename(p) for p in held(one)}
        for n in ("thesis.docx", "movie.mp4", "in.txt", "linked.txt"):
            if n not in got:
                bad("%s: %s is not backed up: %r" % (t, n, sorted(got)))
        if got & {"key.txt", "p.txt"}:
            bad("%s: a left-out file is backed up: %r" % (t, sorted(got)))
        # What a line names still follows, once its old path is gone.
        os.rename(os.path.join(r, "key.txt"), os.path.join(r, "other.txt"))
        os.rename(os.path.join(r, "Private"), os.path.join(r, "Diary"))
        o, _ = expect(0, t + ": renamed", "backup", db, "One", "--scan", any_="left out still")
        got = {os.path.basename(p) for p in held(one)}
        if o.count("left out still") != 2 or got & {"other.txt", "p.txt"}:
            bad("%s: renamed files with an exact line: %r\n%s" % (t, sorted(got), o))

# ---- g3, g4, g11: work that grew with the square of the number of files ------------------------------------
if want("g3"):
    b, db, rs = setup("g3", copies=1)
    r = rs["R"]
    for i in range(12000):
        write(os.path.join(r, "top", "d%03d" % (i // 40), "p%05d.%s" % (i, "lo" if i < 1500 else "jpg")),
              "the same" if i % 3 == 0 else "%d" % i)

    def timed(what, *args, code=0, most=8):
        t = os.times()
        o, e = expect(code, "g3: " + what, *args)
        n = os.times()
        used = n.children_user + n.children_system - t.children_user - t.children_system
        if used > most:
            bad("g3: %s took %.1f s of processor time" % (what, used))
        return o
    timed("the first scan (g4)", "scan", db)
    timed("a backup into 300 new folders (g3)", "backup", db, "One")
    os.rename(os.path.join(r, "top"), os.path.join(r, "top2"))
    timed("a scan after a folder was renamed", "scan", db)
    if "One" not in run("search", db, "p11999")[1]:
        bad("g3: the renamed folder's copies were not kept")
    expect(0, "g3: skip", "skip", db, "--root", "R", "--add", "*.lo")
    timed("the scan that leaves 1500 out", "scan", db)
    o = timed("deleted (g11)", "deleted", db)
    if len(re.findall(r"left out by a skip rule, no longer backed up; as it was [-0-9 :]+: One", o)) != 1500:
        bad("g3: deleted lists %d" % o.count("left out by a skip rule"))
    o = timed("deleted --json (g11)", "deleted", db, "--json")
    if [d["drives"] for d in json.loads(o)] != [["One"]] * 1500:
        bad("g3: deleted --json: %s" % o[:500])

# ---- g5: the PC's clock was wrong during a backup ----------------------------------------------------------
if want("g5") and FAIL:
    for tag, days in (("ahead", 3650), ("hour", 1 / 24), ("behind", 0)):
        b, db, rs = setup("g5" + tag, copies=1)
        r = rs["R"]
        fill(r, 200)
        clock = {"LD_PRELOAD": FAIL, "CLOCK_AHEAD": str(int(days * 86400))}
        later = {} if days else {"LD_PRELOAD": FAIL, "CLOCK_AHEAD": "-86400"}
        expect(0, "g5: back up", "backup", db, "One", "--scan")
        write(os.path.join(r, "new.txt"), "new")
        expect(0, "g5: back up with the clock wrong", "backup", db, "One", "--scan", env=clock)

        def lock(first, last):
            for i in range(first, last):
                os.rename(os.path.join(r, "f%03d.txt" % i), os.path.join(r, "f%03d.txt.locked" % i))
                write(os.path.join(r, "f%03d.txt.locked" % i), "encrypted %d" % i)
        lock(0, 80)
        expect(0, "g5 (%s): an attack is seen" % tag, "scan", db, env=later, any_="WARNING")
        expect(5, "g5 (%s): and not backed up" % tag, "backup", db, "One", env=later)
        expect(0, "g5 (%s): the user says it is theirs" % tag, "backup", db, "One", "--accept-changes", env=later)
        expect(0, "g5 (%s): and it does not come again" % tag, "backup", db, "One", "--scan", env=later, no_any="WARNING")
    # The deletions themselves found while the clock was ahead.
    b, db, rs = setup("g5gone", copies=1)
    r = rs["R"]
    fill(r, 200)
    clock = {"LD_PRELOAD": FAIL, "CLOCK_AHEAD": "8640000"}
    expect(0, "g5: back up", "backup", db, "One", "--scan")
    for i in range(80):
        os.unlink(os.path.join(r, "f%03d.txt" % i))
    expect(0, "g5: deletions, the clock ahead", "scan", db, env=clock, any_="WARNING")
    expect(5, "g5: still held with the clock right", "backup", db, "One", "--scan")
    expect(0, "g5: accepted", "backup", db, "One", "--accept-changes")
    write(os.path.join(r, "f150.txt"), "an ordinary change")
    expect(0, "g5: accepted for good", "backup", db, "One", "--scan", no_any="WARNING")

# ---- g12: the clock changes neither what an accepted change covers nor when a file went ------------------------
if want("g12") and FAIL:
    for tag, scan_s, back_s in (("ahead", 300, 0), ("back", 0, -600)):
        b, db, rs = setup("g12" + tag, copies=1)
        r = rs["R"]
        fill(r, 200)

        def at(s):
            return {"LD_PRELOAD": FAIL, "CLOCK_AHEAD": str(s)}
        expect(0, "g12: back up", "backup", db, "One", "--scan")
        time.sleep(1.1)
        when = time.strftime("%Y-%m-%d %H:%M:%S")
        time.sleep(1.1)
        for i in range(80):
            os.unlink(os.path.join(r, "f%03d.txt" % i))
        expect(0, "g12 (%s): accepted" % tag, "backup", db, "One", "--scan", "--accept-changes", env=at(scan_s))
        expect(0, "g12 (%s): a scan" % tag, "scan", db, env=at(back_s))
        for _ in range(2):
            expect(0, "g12 (%s): it does not come again" % tag, "backup", db, "One", "--scan", no_any="WARNING")
        expect(None, "g12 (%s): all of them come back" % tag, "restore", db, os.path.join(b, "out"), "--before", when, out="203 restored")

# ---- g13: a left-out file renamed, and another saved in its place, as editors do --------------------------
if want("g13"):
    b, db, rs = setup("g13", copies=1)
    r = rs["R"]
    fill(r, 3)
    write(os.path.join(r, "key.txt"), "secret 1")
    write(os.path.join(r, "Priv", "x.txt"), "p1")
    for line in ("/key.txt", "/Priv/"):
        expect(0, "g13: leave out", "skip", db, "--root", "R", "--add", line)
    expect(0, "g13: back up", "backup", db, "One", "--scan")
    os.rename(os.path.join(r, "key.txt"), os.path.join(r, "key.txt~"))
    write(os.path.join(r, "key.txt"), "secret 2")
    os.rename(os.path.join(r, "Priv"), os.path.join(r, "Priv-2025"))
    write(os.path.join(r, "Priv", "y.txt"), "p2")
    for _ in range(2):
        expect(0, "g13: back up again", "backup", db, "One", "--scan")
    o, _ = expect(0, "g13: the list", "skip", db, "--root", "R")
    for line in ("/key.txt", "/key.txt~", "/Priv/", "/Priv-2025/"):
        if line not in o.split():
            bad("g13: not in the list: %s" % line)
    o, _ = expect(0, "g13: nothing of it is known", "tree", db)
    # The tree names what is left out, and nothing in it.
    if " x.txt" in o or " y.txt" in o or [x for x in o.splitlines() if ("key.txt" in x or "Priv" in x) and "left out by a skip rule, not backed up" not in x]:
        bad("g13: backed up: %s" % o)

# ---- g14: only on a drive marked lost: said so by the plan, and no slower with every file ------------------
if want("g14"):
    b, db, rs = setup("g14", copies=1)
    r = rs["R"]
    fill(r, 3000)
    expect(0, "g14: back up", "backup", db, "One", "--scan")
    write(os.path.join(r, "f000.txt"), "changed since")
    expect(0, "g14: scan", "scan", db)
    expect(0, "g14: lost", "drive-lost", db, "One", "lost", "--yes")
    os.rename(os.path.join(b, "One"), os.path.join(b, "gone"))
    expect(None, "g14: the plan", "restore-plan", db, no_any="no good copy left")
    t = os.times()
    expect(None, "g14: tree", "tree", db, "--json")
    used = os.times().children_user + os.times().children_system - t.children_user - t.children_system
    if used > 2:
        bad("g14: tree --json took %.1f s of processor time" % used)

# ---- g15: the newest database copy of an encrypted database is damaged --------------------------------------
if want("g15"):
    b, db, rs = setup("g15", copies=1)
    fill(rs["R"], 3)
    pw = {"BRODALF_PASSPHRASE": "one two three four"}
    expect(0, "g15: a passphrase", "passphrase", db, env=dict(pw, BRODALF_NEW_PASSPHRASE=pw["BRODALF_PASSPHRASE"]))
    expect(0, "g15: encrypt the database", "encrypt-database", db, "on", env=pw)
    expect(0, "g15: back up", "backup", db, "One", "--scan", env=pw)
    write(os.path.join(rs["R"], "more.txt"), "more")
    expect(0, "g15: back up again", "backup", db, "One", "--scan", env=pw)
    kept = [os.path.join(x, f) for x, _, fs in os.walk(os.path.join(b, "One")) for f in fs if f.startswith("catalog-r")]
    newest = max(kept)
    size = os.path.getsize(newest)
    with open(newest, "wb") as f:
        f.write(b"\0" * size)
    expect(0, "g15: an older copy is recovered", "recover", os.path.join(b, "One"), os.path.join(b, "rec.brodalf"), env=pw,
           err="does not open")

# ---- g6: what restore --changed brings back, and that it is not nothing ------------------------------------
if want("g6"):
    b, db, rs = setup("g6", copies=1)
    r = rs["R"]
    fill(r, 200)

    def locked(first, last):
        for i in range(first, last):
            os.unlink(os.path.join(r, "f%03d.txt" % i))
            write(os.path.join(r, "f%03d.locked" % i), "encrypted %d" % i)
    expect(0, "g6: back up", "backup", db, "One", "--scan")
    locked(0, 30)
    expect(0, "g6: a small burst goes through", "backup", db, "One", "--scan")
    locked(30, 120)
    expect(5, "g6: the rest is seen", "backup", db, "One", "--scan",
           out=["90 of the", "It also puts back 30 files deleted from their folders earlier"])
    o, _ = expect(0, "g6: changed names both", "changed", db, out="30 files were deleted from their folders earlier")
    if o.count("deleted from its folder") != 120:
        bad("g6: changed lists %d" % o.count("deleted from its folder"))
    j = js("g6: changed --json", 0, "changed", db)
    if len(j) != 120 or sum(x.get("deleted_earlier", 0) for x in j) != 30:
        bad("g6: changed --json: %d" % len(j))
    out = os.path.join(b, "out")
    expect(0, "g6: undo", "restore", db, out, "--changed", out="120 restored")
    expect(0, "g6: accept", "backup", db, "One", "--accept-changes")
    expect(None, "g6: accepted ones stay gone", "restore", db, os.path.join(b, "o2"), "--changed", out=" 0 restored")
    # A drive that was away for ordinary weeks: preview warns, and its hint works.
    b, db, rs = setup("g6b", copies=2)
    r, two = rs["R"], os.path.join(b, "Two")
    fill(r, 200)
    expect(0, "g6: back up to both", "backup", db, "One", "Two", "--scan")
    os.rename(two, two + "-away")
    for w in range(8):
        for i in range(w * 7, w * 7 + 7):
            os.unlink(os.path.join(r, "f%03d.txt" % i))
        expect(0, "g6: week %d" % w, "backup", db, "One", "--scan")
    os.rename(two + "-away", two)
    o, _ = expect(0, "g6: preview", "preview", db, two, out="WARNING")
    if "brodalf-cli restore %s <folder to restore to> --changed" % db not in o:
        bad("g6: preview does not name the restore\n" + o)
    expect(0, "g6: the hint", "restore", db, os.path.join(b, "back"), "--changed", out="56 restored")
    expect(5, "g6: a backup says the same", "backup", db, "Two", any_="WARNING")

# ---- g7: a file that changed and that no scan could read --------------------------------------------------
if want("g7"):
    b, db, rs = setup("g7")
    r = rs["R"]
    expect(0, "g7: back up", "backup", db, "One", "Two", "--scan")
    before = open(os.path.join(r, "R001.txt")).read()
    time.sleep(1.1)
    write(os.path.join(r, "R001.txt"), "changed, and longer than it was before")
    lock = {"BRODALF_TEST_UNREADABLE": "R001.txt"}
    expect(None, "g7: scan", "scan", db, env=lock)
    expect(None, "g7: back up", "backup", db, "One", "Two")

    def older(what, code, *args, n=1, **kw):
        out = os.path.join(b, "out-" + re.sub(r"\W", "", what))
        expect(code, "g7: " + what, "restore", db, out, *args, any_=["back as an older version", "none could read the newest"], **kw)
        if open(os.path.join(out, "R001.txt")).read() != before:
            bad("g7: %s: other contents" % what)
        j = js("g7: %s --json" % what, code, "restore", db, out + "-json", *args)
        if (j["files_older_version"], j.get("files_older_unread")) != (n, n):
            bad("g7: %s --json: %r" % (what, j))
        expect(None, "g7: %s, planned" % what, "restore-plan", db, *args, out="older version")
        j = js("g7: %s, planned --json" % what, None, "restore-plan", db, *args)
        if j["files_older_version"] != n:
            bad("g7: %s, planned --json: %r" % (what, j))

    def versions(what):
        o, _ = expect(0, "g7: versions, " + what, "versions", db, "R", "R001.txt", out=["the file changed since v1", "older version"])
        if " current " in o:
            bad("g7: versions, %s: %s" % (what, o))
        if any(x["current"] or not x.get("changed_since_read") for x in js("g7: versions --json", 0, "versions", db, "R", "R001.txt")):
            bad("g7: versions --json, %s" % what)
    older("all", 2)
    versions("there")
    expect(0, "g7: another file is current", "versions", db, "R", "R002.txt", out=" current ", no_out="changed since")
    os.unlink(os.path.join(r, "R001.txt"))
    os.unlink(os.path.join(r, "R002.txt"))
    expect(None, "g7: scan", "scan", db)
    o, _ = expect(0, "g7: deleted", "deleted", db)
    line = {l.split("/")[1][:8]: l for l in o.split("\n") if "R/R00" in l}
    if "an older version is on One, Two" not in line["R001.txt"] or "read" not in line["R001.txt"] or "older" in line["R002.txt"]:
        bad("g7: deleted\n" + o)
    j = {d["path"]: d for d in js("g7: deleted --json", 0, "deleted", db)}
    if j["R001.txt"]["drives"] or j["R001.txt"]["older_version_drives"] != ["One", "Two"] or j["R001.txt"]["backed_up"] or \
            not j["R001.txt"].get("changed_since_read") or j["R002.txt"]["drives"] != ["One", "Two"]:
        bad("g7: deleted --json: %r" % j)
    older("deleted ones", 2, "--deleted")
    versions("deleted")
    j = js("g7: at-risk", None, "at-risk", db)
    if j.get("deleted_kept", 1) != 1:
        bad("g7: at-risk --json: %r" % j)
    # Read after all, it is the current version again.
    write(os.path.join(r, "R001.txt"), "changed, and longer than it was before")
    expect(0, "g7: back up", "backup", db, "One", "Two", "--scan")
    expect(0, "g7: whole", "restore", db, os.path.join(b, "whole"), no_any="older version")

# ---- g8: the backup itself reads what a scan could not -----------------------------------------------------
if want("g8"):
    b, db, rs = setup("g8", drives=("One", "Two", "Three"))
    r = rs["R"]
    expect(0, "g8: back up", "backup", db, "One", "Two", "--scan")
    write(os.path.join(r, "R001.txt"), "changed, and longer than it was before")
    lock = {"BRODALF_TEST_UNREADABLE": "R001.txt"}
    expect(None, "g8: scan", "scan", db, env=lock)
    expect(2, "g8: still not readable", "backup", db, "Two", env=lock)
    expect(0, "g8: read and copied after all", "backup", db, "Three", out="3 copied", no_any="could not read")
    j = js("g8: --json", 0, "backup", db, "Three")
    if j.get("files_unread") != 0:
        bad("g8: --json: %r" % j)

# ---- g9: a smaller drive test does not clear a failed one -------------------------------------------------
if want("g9"):
    b, db, rs = setup("g9", copies=1)
    one = os.path.join(b, "One")
    MB = 1 << 20
    expect(0, "g9: back up", "backup", db, "One", "--scan")

    def test(mb, code, spoil=None, **kw):
        env = {"BRODALF_TEST_FREE": str(mb * MB)}
        expect(0, "g9: write %d MB" % mb, "drive-test", db, "One", "write", "--yes", env=env)
        fs = sorted(p for p in held(one, ".bin") if "drive-test" in p)
        if spoil is not None:
            with open(os.path.join(one, fs[int(spoil * len(fs))]), "r+b") as f:
                f.write(b"x" * 512)
        rc, o, e = run("drive-test", db, "One", "read", *(["--json"] if kw.pop("j", 0) else []), env=env)
        if rc != code:
            bad("g9: read %d MB: exit %d\n%s%s" % (mb, rc, o, e))
        if held(one, ".bin"):
            bad("g9: test data left")
        return o

    def failed(what, yes):
        st = js("g9: drives", None, "drives", db)[0]
        if (st["drive_test"] == "failed", st["uncounted_why"] == "failed_drive_test") != (yes, yes):
            bad("g9: %s: %r" % (what, st))
    test(30, 2, spoil=0.9)
    failed("a fault near the end", True)
    o = test(2, 2)
    if "stays FAILED" not in o or "30 MB" not in o:
        bad("g9: the words\n" + o)
    failed("a small test after it", True)
    j = json.loads(test(2, 2, j=1))
    if j["drive_test"] == "passed" or j.get("failed_test_bytes") != 30 * MB:
        bad("g9: --json: %r" % j)
    test(2, 2, spoil=0)
    test(3, 2)
    failed("small tests, one failed", True)
    test(30, 0)
    failed("a test as big", False)
    test(2, 0)  # and a small one is enough again
    failed("passed since", False)

# ---- g10: more files that do not fit than are named --------------------------------------------------------
if want("g10") and FAIL:
    b, db, rs = setup("g10", copies=1)
    r = rs["R"]
    for i in range(130):
        write(os.path.join(r, "big%03d.txt" % i), ("%03d" % i) * 2000)
    expect(0, "g10: back up", "backup", db, "One", "--scan")
    for room, short in ((60000, 121), (400000, 0)):
        out = os.path.join(b, "out%d" % room)
        env = {"LD_PRELOAD": FAIL, "FULL_DIR": out, "FULL_BYTES": str(room)}
        os.makedirs(out)
        o, _ = expect(1, "g10: restore", "restore", db, out, env=env)
        n = 133 - len(held(out))
        named = o.count("the disk is full. It was not restored")
        if n > 100:
            want_ = "%d files could not be written where they go: 100 of them are named above, with why, and %d more" % (n, n - 100)
            if named != 100 or want_ not in o or "each is named above" in o or "%d more files did not fit there" % (n - 100) not in o:
                bad("g10: %d of %d named\n%s" % (named, n, o[-1500:]))
        elif named != n or "each is named above, with why" not in o:
            bad("g10: %d of %d named\n%s" % (named, n, o[-1500:]))
        shutil.rmtree(out)
        os.makedirs(out)
        j = js("g10: --json", 1, "restore", db, out, env=env)["output"]
        n = 133 - len(held(out))
        if j["files_no_room"] != n or len(j["no_room_for"]) != min(n, 100) or not j["no_room_for"][0].startswith(out):
            bad("g10: --json: %d, %r" % (n, {k: v if k != "no_room_for" else len(v) for k, v in j.items()}))

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
