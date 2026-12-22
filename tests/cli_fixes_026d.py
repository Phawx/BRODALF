#!/usr/bin/env python3
"""Helper d of the fixes to the 0.26.0 critique: long names, restores by a
date, the mass-change guard and restoring. Each block is named by the
critique's finding number it checks; "25-27" and so on are findings of the
0.25.0 critique.

Run as  cli_fixes_026d.py <brodalf-cli-hw> <empty work folder>
        [--fail=<fail_io.so>] [--kill=<kill_at_rename.so>] [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own, so the copies count, and BRODALF_TEST_SPACE makes a folder a
small disk.
"""
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
OPTS = dict(a[2:].split("=", 1) for a in sys.argv[3:] if a.startswith("--") and "=" in a)
FAIL = os.path.abspath(OPTS["fail"]) if "fail" in OPTS else None
KILL = os.path.abspath(OPTS["kill"]) if "kill" in OPTS else None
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


def hint_after(text, start):
    """The command printed after start (up to the end of its line, or a ')'
    that closes the bracket it is in), as the words a shell gives it."""
    i = text.find(start)
    if i < 0:
        return None
    line = text[i:].split("\n", 1)[0]
    words = shlex.split(line.split(" says why")[0].split(" reads them back")[0])
    return words


def run_hint(what, words, code=0):
    """Runs a printed command as printed (brodalf-cli itself is this build)."""
    if words and words[0] == "brodalf-cli":
        words = words[1:]
    rc, o, e = run(*words)
    if rc != code:
        bad("%s: the hint %r exits %d, not %d\n%s%s" % (what, " ".join(words), rc, code, o, e))
    return o, e


def json_of(o):
    try:
        return json.loads(o)
    except ValueError:
        for l in o.splitlines():
            if l.startswith("{") or l.startswith("["):
                try:
                    return json.loads(l)
                except ValueError:
                    pass
    return None



def tree_of(folder):
    """{path below folder: contents} of every file there."""
    out = {}
    for d, _, fs in os.walk(folder):
        for f in fs:
            p = os.path.join(d, f)
            with open(p, "rb") as h:
                out[os.path.relpath(p, folder)] = h.read()
    return out


def temps(folder):
    return sorted(p for p in tree_of(folder) if p.endswith(".brodalf-tmp"))


# ---- 5: names of 230 to 255 characters go to every drive, and come back -----------------
if want("5"):
    b, r, db, ds = setup("n5", ("Plain",), n=1)
    PW = {"BRODALF_PASSPHRASE": "long names 5", "BRODALF_NEW_PASSPHRASE": "long names 5"}
    names = ["n%03d-" % n + "x" * (n - 9) + ".txt" for n in (237, 238, 243, 244, 249, 250, 255)]
    names += ["c" * 255, "\u65e5" * 83 + "ab.txt", "\u00e9" * 125 + ".jpg"]
    for n in names:
        write(os.path.join(r, n), "one " + n)
    for name, opts in (("Sealed", ["--encrypt"]), ("Hidden", ["--encrypt", "--hide-names"])):
        d = os.path.join(b, name)
        os.makedirs(d)
        disk(d, "n5" + name)
        expect(0, "5: drive %s" % name, "drive", db, d, name, *opts, env=PW if name == "Sealed" else {"BRODALF_PASSPHRASE": "long names 5"})
        ds[name] = d
    want_tree = tree_of(r)
    for name in ds:
        expect(0, "5: back up to %s" % name, "backup", db, name, "--scan", env=PW, no_any="too long")
    first = tree_of(r)
    # New contents of each: the older copy stays, the new one goes beside it (.vN).
    for n in names:
        write(os.path.join(r, n), "two, longer " + n)
    want_tree = tree_of(r)
    for name in ds:
        expect(0, "5: back up the edits to %s" % name, "backup", db, name, "--scan", "--accept-changes", env=PW,
               no_any=["too long", "cannot"])
        expect(0, "5: check %s" % name, "verify", db, name, env=PW)
    o, e = expect(0, "5: need", "need", db, env=PW)
    for name in ds:
        others = [x for x in ds if x != name]
        for x in others:
            unplug(ds[x])
        out = os.path.join(b, "out-" + name)
        expect(0, "5: restore from %s" % name, "restore", db, out, env=PW)
        if tree_of(os.path.join(out)) != want_tree:
            bad("5: what came back from %s is not what was backed up: %s" % (
                name, sorted(set(want_tree) ^ set(tree_of(out)))[:3]))
        for x in others:
            plug(ds[x])
    # A copy found damaged is moved aside (.damaged) and written again.
    top = os.path.join(ds["Plain"], "BRODALF")
    hit = [p for p in tree_of(top) if ".versions" in p and os.path.basename(p)[:5] == "n255-"]
    if len(hit) != 1:
        bad("5: the new version of the 255-character name is not under .versions: %r" % hit)
    else:
        p = os.path.join(top, hit[0])
        with open(p, "r+b") as f:
            f.write(b"XXX")
        expect(2, "5: check finds it", "check", db, "Plain")
        expect(0, "5: written again", "backup", db, "Plain")
    # Beside a file already there: "name (restored <day>).ext".
    out = os.path.join(b, "beside")
    for n in names:
        write(os.path.join(out, n), "mine")
    expect(0, "5: keep both", "restore", db, out, "--keep-both", no_any="too long")
    got = tree_of(out)
    if sorted(v for k, v in got.items() if v != b"mine") != sorted(want_tree.values()):
        bad("5: not every long name came back beside the file there")

    # What a kill leaves is BRODALF's own, under the short name and the old one.
    if KILL:
        out = os.path.join(b, "killed")
        k = {"LD_PRELOAD": KILL, "KILL_AT_RENAME": names[6]}
        run("restore", db, out, "--yes", env=k)
        left = [p for p in temps(out) if p.startswith("~")]
        if not left:
            bad("5: a killed restore left no short temp name: %r" % temps(out))
        write(os.path.join(out, names[2] + ".brodalf-tmp"), "old style")
        write(os.path.join(out, "~0123456789abcdef01234567.brodalf-tmp"), "someone's own")
        expect(0, "5: restore again", "restore", db, out, "--yes")
        if temps(out) != ["~0123456789abcdef01234567.brodalf-tmp"]:
            bad("5: half-written files of the restore still there: %r" % temps(out))
        # On the drive: a killed backup's, cleared by the next one.
        n = "k" * 250 + ".txt"
        write(os.path.join(r, n), "three")
        run("backup", db, "Plain", "--scan", env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": n})
        left = temps(top)
        if len(left) != 1 or not os.path.basename(left[0]).startswith("~"):
            bad("5: a killed backup left %r" % left)
        expect(0, "5: back up after the kill", "backup", db, "Plain", "--scan")
        if temps(top):
            bad("5: the killed backup's temp file is still on the drive: %r" % temps(top))


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
