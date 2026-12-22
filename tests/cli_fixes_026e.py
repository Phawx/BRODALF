#!/usr/bin/env python3
"""Helper e of the 0.26.0 critique: readable copies of an encrypted folder,
lost drives in the lists of who can still read your files, the full copies
by drive, extra places, export, and what is left of earlier fixes. Each
block is named by the critique's finding number.

Run as  cli_fixes_026e.py <brodalf-cli-hw> <empty work folder> [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own, so the copies count, and BRODALF_TEST_SPACE makes a folder a
small disk.
"""
import json
import os
import re
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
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


def json_out(*args, env=None, code=0):
    o, e = expect(code, " ".join(args[:1]) + " --json", *(list(args) + ["--json"]), env=env)
    try:
        return json.loads(o)
    except ValueError as x:
        bad("%s --json is not one JSON value: %s\n%s" % (args[0], x, o))
        return {}


def holding(folder, text):
    """How many files under folder can be read for text."""
    n = 0
    for d, _, names in os.walk(folder):
        for name in names:
            with open(os.path.join(d, name), "rb") as f:
                n += text.encode() in f.read()
    return n


PW = {"BRODALF_PASSPHRASE": "correct horse battery"}


def set_pass(db, new=PW["BRODALF_PASSPHRASE"], old=None):
    e = {"BRODALF_NEW_PASSPHRASE": new}
    if old:
        e["BRODALF_PASSPHRASE"] = old
    return expect(0, "passphrase", "passphrase", db, env=e)


# ---- 15: every readable copy of an encrypted folder stays counted --------------------
if want("15"):
    b, r, db, ds = setup("p15", ("Old", "Gift"), n=1)
    place = os.path.join(b, "place")
    os.makedirs(place)
    disk(place, "p15place")
    for i in range(4):
        write(os.path.join(r, "Taxes", "t%d.txt" % i), "secretword %d" % i)
    write(os.path.join(r, "letter.txt"), "secretword letter")
    expect(0, "15: place", "place", db, place, "Folder on the laptop")
    expect(0, "15: scan", "scan", db)
    expect(0, "15: star", "star", db, "R", "Taxes/t0.txt")
    expect(0, "15: back up", "backup", db, "Old", "Gift", "Folder on the laptop")
    set_pass(db)
    expect(0, "15: encrypt-folder", "encrypt-folder", db, "R", "Taxes", env=PW)

    def counted(what, on):
        j = json_out("encrypted-folders", db, env=PW)
        got = {x["drive"]: x["copies"] for x in j.get("plain_copies_on") or []}
        if got != on or j.get("plain_copies") != sum(on.values()):
            bad("15: %s: plain_copies %r on %r, but %r are there" % (what, j.get("plain_copies"), got, on))
        return j

    def there():
        n = {"Old": holding(ds["Old"], "secretword"), "Gift": holding(ds["Gift"], "secretword"),
             "Folder on the laptop": holding(place, "secretword")}
        return {k: v for k, v in n.items() if v}

    first = there()
    first = {k: v - (0 if k.startswith("Folder") else 1) for k, v in first.items()}  # letter.txt is not in Taxes yet
    counted("right after", first)
    # One edited, one moved in, one deleted.
    write(os.path.join(r, "Taxes", "t0.txt"), "changed since, a longer text")
    write(os.path.join(r, "Taxes", "t1.txt"), "changed since, a longer text 1")
    os.rename(os.path.join(r, "letter.txt"), os.path.join(r, "Taxes", "letter.txt"))
    os.remove(os.path.join(r, "Taxes", "t2.txt"))
    expect(0, "15: scan", "scan", db, env=PW)
    counted("after the scan", there())
    expect(0, "15: back up", "backup", db, "Old", "Gift", "Folder on the laptop", env=PW)
    if holding(ds["Old"], "secretword") != 5:
        bad("15: the plain files were not left on the drive")
    counted("after the backup", there())
    expect(0, "15: encrypted-folders", "encrypted-folders", db, env=PW,
           out=['5 on "Old"', '5 on "Gift"', '1 on the extra place "Folder on the laptop"', "earlier versions and deleted files too"])
    # The deleted file no longer tracked: its copies are there all the same.
    expect(0, "15: deleted-forget", "deleted-forget", db, "R", "Taxes/t2.txt", "--yes", env=PW)
    counted("after deleted-forget", there())
    # Deleted by hand on the drive: a check finds them gone, and they are no
    # longer named.
    os.remove([os.path.join(d, n) for d, _, ns in os.walk(ds["Old"]) for n in ns if n == "letter.txt"][0])
    os.remove([os.path.join(d, n) for d, _, ns in os.walk(ds["Old"]) for n in ns if n == "t2.txt"][0])
    expect(0, "15: verify", "verify", db, "Old", env=PW)
    counted("after two were deleted by hand", there())
    # A wiped drive holds none of them.
    shutil.rmtree(ds["Gift"])
    os.makedirs(ds["Gift"])
    expect(0, "15: wiped", "drive", db, ds["Gift"], "--wiped", "Gift", "--yes", env=PW)
    counted("after a wipe", there())

# ---- 16: a lost drive is named among those that can still be read --------------------
if want("16"):
    b, r, db, ds = setup("p16", ("One", "Two"), n=2)
    enc = os.path.join(b, "Enc")
    os.makedirs(enc)
    disk(enc, "p16enc")
    write(os.path.join(r, "Taxes", "t.txt"), "secretword")
    set_pass(db)
    expect(0, "16: Enc", "drive", db, enc, "Enc", "--encrypt", env=PW)
    expect(0, "16: scan", "scan", db, env=PW)
    expect(0, "16: back up", "backup", db, "One", "Two", "Enc", env=PW)
    expect(0, "16: encrypt-folder", "encrypt-folder", db, "R", "Taxes", env=PW)
    unplug(ds["Two"])
    unplug(enc)
    expect(0, "16: Two lost", "drive-lost", db, "Two", "lost", "--yes", env=PW)
    expect(0, "16: Enc lost", "drive-lost", db, "Enc", "broken", "--yes", env=PW)
    o, _ = expect(0, "16: encrypted-folders", "encrypted-folders", db, env=PW, out=['1 on "One"', '1 on "Two" (marked lost'])
    j = json_out("encrypted-folders", db, env=PW)
    if j.get("plain_copies") != 2 or [(x["drive"], x.get("lost")) for x in j["plain_copies_on"]] != [("One", ""), ("Two", "lost")]:
        bad("16: plain_copies_on: %r" % j)
    o, e = expect(0, "16: new passphrase", "passphrase", db,
                  env={"BRODALF_PASSPHRASE": PW["BRODALF_PASSPHRASE"], "BRODALF_NEW_PASSPHRASE": "another long one 9"})
    if not re.search(r"Enc \(marked broken\): \d+ cop(y|ies), as last counted", o + e):
        bad("16: passphrase does not name the lost drive\n" + o + e)

# ---- 17: each full copy has its own drives' copies not read back ------------------------
if want("17"):
    b, r, db, ds = setup("p17", ("Alpha", "Beta"), n=8)
    expect(0, "17: scan", "scan", db)
    expect(0, "17: back up", "backup", db, "Alpha", "Beta")
    expect(0, "17: check Beta", "verify", db, "Beta")
    j = json_out("sets", db)
    got = [(x["files_done"], x["files_read_back"], [(d["drive"], d["files_read_back"]) for d in x.get("drives", [])]) for x in j]
    if got != [(8, 0, [("Alpha", 0)]), (8, 8, [("Beta", 8)])]:
        bad("17: sets: %r" % got)
    o, _ = expect(0, "17: sets", "sets", db, out=['on "Alpha"; 8 written, not read back yet', 'on "Beta"', '"Alpha" --unread'])
    # New files on Alpha only, not read back: they are Alpha's, whichever was checked last.
    expect(0, "17: check Alpha", "verify", db, "Alpha")
    fill(r, 3, prefix="new")
    expect(0, "17: scan", "scan", db)
    expect(0, "17: back up Beta", "backup", db, "Beta")
    j = json_out("sets", db)
    got = [[(d["drive"], d["files"], d["files_read_back"]) for d in x.get("drives", [])] for x in j]
    if got != [[("Beta", 11, 8)], [("Alpha", 8, 8)]]:
        bad("17: sets with 3 copies on Beta not read back: %r" % got)

# ---- 52: a lost drive's copies are none to count on ------------------------------------
if want("52"):
    b, r, db, ds = setup("p52", ("A", "B"), n=2)
    set_pass(db)
    expect(0, "52: encrypt-folder", "encrypt-folder", db, "R", "", env=PW)
    expect(0, "52: scan", "scan", db, env=PW)
    expect(0, "52: back up", "backup", db, "A", "B", env=PW)
    write(os.path.join(r, "f000.txt"), "a new and longer text of the file")
    expect(0, "52: scan", "scan", db, env=PW)
    expect(0, "52: back up", "backup", db, "A", env=PW)
    expect(0, "52: old-versions", "old-versions", db, env=PW, out="f000.txt")
    expect(0, "52: A lost", "drive-lost", db, "A", "lost", "--yes", env=PW)
    j = json_out("encrypted-folders", db, env=PW)
    if j.get("encrypted_copies") != 1 or j.get("files_waiting") != 1:
        bad("52: encrypted-folders counts the lost drive: %r" % j)
    expect(0, "52: B lost", "drive-lost", db, "B", "broken", "--yes", env=PW)
    j = json_out("encrypted-folders", db, env=PW)
    if j.get("encrypted_copies") != 0 or j.get("files_waiting") != 2:
        bad("52: encrypted-folders counts lost drives: %r" % j)
    expect(0, "52: old-versions, both lost", "old-versions", db, env=PW, no_out="f000.txt")


# ---- (new blocks above this line) ----
if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
