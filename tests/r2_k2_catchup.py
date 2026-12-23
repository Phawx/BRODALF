#!/usr/bin/env python3
"""Bringing files up to date in the person's own folders (catch-up) when
things are not as they should be: at no moment, and in no end, are the only
good contents of a file gone.

Run as  r2_k2_catchup.py <brodalf-cli-hw> <empty work folder> [block ...]
(POSIX only). brodalf-cli-hw is the command line with tests/hw_hook.c.
"""
import json
import os
import shutil
import subprocess
import sys
import time

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
ONLY = set(sys.argv[3:])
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
    expect(0, "%s: scan" % tag, "scan", db)
    return b, r, db, ds


def unplug(d):
    os.rename(d, d + "-away")


def plug(d):
    os.rename(d + "-away", d)


def read(path):
    with open(path) as f:
        return f.read()


def js(what, *args, env=None):
    rc, o, e = run(*args, "--json", env=env)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: no JSON (exit %d)\n%s%s" % (what, rc, o, e))
        return {}


def tree(folder):
    got = {}
    for d, _, names in os.walk(folder):
        for n in names:
            p = os.path.join(d, n)
            got[os.path.relpath(p, folder)] = read(p)
    return got


def spoil(folder, text):
    """Every copy in folder that holds text gets one byte of it changed."""
    n = 0
    for d, _, names in os.walk(folder):
        for name in names:
            p = os.path.join(d, name)
            with open(p, "rb") as f:
                data = f.read()
            if data != text.encode():
                continue
            st = os.stat(p)
            os.chmod(p, 0o600)
            with open(p, "r+b") as f:
                f.write(b"#")
            os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
            n += 1
    return n


OLD = "contents of f%03d.txt"
NEW = "newest contents of file %03d, longer"


def new_pc(tag, extra=None, only_red=False):
    """f000 to f002 changed and n0, n1 made after Red was last backed up;
    the files here come from Red, the database from Blue, and Red is away."""
    b, r, db, ds = setup(tag, ("Red", "Blue"), n=20)
    expect(0, tag + ": first", "backup", db, ds["Red"], *([] if only_red else [ds["Blue"]]), "--scan")
    old = tree(r)
    unplug(ds["Red"])
    for i in range(3):
        write(os.path.join(r, "f%03d.txt" % i), NEW % i)
    write(os.path.join(r, "n0.txt"), "made later 0")
    write(os.path.join(r, "folder", "deep", "n1.txt"), "made later 1")
    if extra:
        extra(r)
    expect(0, tag + ": Blue", "backup", db, ds["Blue"], "--scan")
    full = tree(r)
    shutil.rmtree(r)
    plug(ds["Red"])
    home = os.path.join(b, "home")
    disk(home, tag + "H")
    for p, text in old.items():
        write(os.path.join(home, p), text)
    unplug(ds["Red"])
    db2 = os.path.join(b, "new.brodalf")
    expect(None, tag + ": recover", "recover", ds["Blue"], db2)
    expect(0, tag + ": root-move", "root-move", db2, "R", home)
    return b, home, db2, ds, full


def same(what, got, want_):
    if got != want_:
        bad("%s: %r" % (what, sorted(set(got.items()) ^ set(want_.items()))))


if want("fine"):
    b, home, db, ds, full = new_pc("fine")
    write(home + "/f001.txt", full["f001.txt"])  # brought up to date by hand since the scan
    expect(0, "fine: scan", "scan", db, out="4 files are not brought up to date yet")
    write(home + "/f002.txt", full["f002.txt"])
    expect(0, "fine: catch-up", "catch-up", db, out="4 files are up to date now")
    same("fine", tree(home), full)

if want("bad-copy"):
    # The only drive here has the older version, but it does not read back right.
    b, home, db, ds, full = new_pc("badcopy")
    expect(0, "bad-copy: scan", "scan", db, out="5 files are not brought up to date yet")
    if not spoil(ds["Blue"], OLD % 1):
        bad("bad-copy: no copy found to spoil")
    expect(0, "bad-copy: catch-up", "catch-up", db, out=["5 files are up to date now", "1 file's older version stays beside"],
           any_="f001.txt.brodalf-older, as no drive plugged in now has a copy of it that reads back right")
    same("bad-copy", tree(home), dict(full, **{"f001.txt.brodalf-older": OLD % 1}))
    expect(0, "bad-copy: scan after", "scan", db, out=["1 file is not new", "0 changed", "0 deleted"], no_out="not brought up to date")

if want("only-red"):
    # The older versions are only on a drive that is not here.
    b, home, db, ds, full = new_pc("onlyred", only_red=True)
    expect(0, "only-red: scan", "scan", db)
    expect(0, "only-red: catch-up", "catch-up", db, out="files' older version stays beside")
    want_ = dict(full)
    want_.update({"f%03d.txt.brodalf-older" % i: OLD % i for i in range(3)})
    same("only-red", tree(home), want_)

if want("in-use"):
    b, home, db, ds, full = new_pc("inuse")
    expect(0, "in-use: scan", "scan", db)
    with open(home + "/f000.txt", "a") as held:
        expect(2, "in-use: catch-up", "catch-up", db, any_="f000.txt is open in another program: left as it is", out="4 files are up to date now")
        held.write(", and more work")
    same("in-use", tree(home), dict(full, **{"f000.txt": OLD % 0 + ", and more work"}))

if want("links"):
    b, home, db, ds, full = new_pc("links")
    expect(0, "links: scan", "scan", db)
    away = os.path.join(b, "elsewhere.txt")
    os.rename(home + "/f000.txt", away)
    os.symlink(away, home + "/f000.txt")
    os.mkdir(os.path.join(b, "other"))
    os.symlink(os.path.join(b, "other"), home + "/folder")
    expect(2, "links: catch-up", "catch-up", db, any_="is a link")
    if not os.path.islink(home + "/f000.txt") or read(away) != OLD % 0 or os.listdir(os.path.join(b, "other")):
        bad("links: a link was followed or replaced")
    if tree(home).get("f001.txt") != full["f001.txt"]:
        bad("links: the others were not brought up to date")

if want("same-size"):
    # Of the size of the last version, but not it: a file of the person's
    # where a missing one goes, and an older version beside one set aside.
    def extra(r):
        write(r + "/f003.txt", (OLD % 3).upper())
    b, home, db, ds, full = new_pc("samesize", extra)
    expect(0, "same-size: scan", "scan", db, out="6 files are not brought up to date yet")
    write(home + "/n0.txt", "MADE LATER 0")
    write(home + "/f003.txt.brodalf-older", "from who knows when")
    expect(2, "same-size: catch-up", "catch-up", db, out=["4 files are up to date now", "2 files were left as they were"],
           any_="there is a " + home + "/f003.txt.brodalf-older already")
    same("same-size", tree(home), dict(full, **{"n0.txt": "MADE LATER 0", "f003.txt": OLD % 3,
                                                "f003.txt.brodalf-older": "from who knows when"}))

if want("two-names"):
    # Cut short in the middle of the rename: one file, both names.
    b, home, db, ds, full = new_pc("twonames")
    expect(0, "two-names: scan", "scan", db)
    os.link(home + "/f000.txt", home + "/f000.txt.brodalf-older")
    write(home + "/n0.txt.brodalf-tmp", "made la")
    write(home + "/mine.brodalf-tmp", "not BRODALF's")
    expect(0, "two-names: catch-up", "catch-up", db, out="5 files are up to date now")
    same("two-names", tree(home), dict(full, **{"mine.brodalf-tmp": "not BRODALF's"}))

if want("equal"):
    # Changed and changed back: two versions, one contents.
    def extra(r):
        write(r + "/f004.txt", "for a while")
        expect(0, "equal: between", "backup", os.path.join(WORK, "equal", "c.brodalf"), os.path.join(WORK, "equal", "Blue"), "--scan")
        write(r + "/f004.txt", OLD % 4)
    b, home, db, ds, full = new_pc("equal", extra)
    expect(0, "equal: scan", "scan", db, out="5 files are not brought up to date yet")
    expect(0, "equal: catch-up", "catch-up", db)
    same("equal", tree(home), full)

def folder_for_file(r):
    os.remove(r + "/f005.txt")
    write(r + "/f005.txt/in/here.txt", "a folder now")


if want("no-good-copy"):
    # A folder goes where a file is, and nothing newer reads back right:
    # what was set aside goes back.
    b, home, db, ds, full = new_pc("nogood", folder_for_file)
    expect(0, "no-good-copy: scan", "scan", db)
    before = tree(home)
    for text in [NEW % i for i in range(3)] + ["made later 0", "made later 1", "a folder now"]:
        if not spoil(ds["Blue"], text):
            bad("no-good-copy: no copy of %r" % text)
    expect(2, "no-good-copy: catch-up", "catch-up", db)
    same("no-good-copy", tree(home), before)

if want("folder-for-file"):
    b, home, db, ds, full = new_pc("forfile", folder_for_file)
    expect(0, "folder-for-file: scan", "scan", db)
    expect(0, "folder-for-file: catch-up", "catch-up", db)
    same("folder-for-file", tree(home), full)

if want("no-root"):
    b, home, db, ds, full = new_pc("noroot")
    expect(0, "no-root: scan", "scan", db)
    os.rename(home, home + "-away")
    expect(2, "no-root: catch-up", "catch-up", db)
    if os.path.exists(home):
        bad("no-root: the folder was made again")

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
shutil.rmtree(WORK, ignore_errors=True)
print("ok")
