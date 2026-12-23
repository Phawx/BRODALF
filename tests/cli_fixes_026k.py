#!/usr/bin/env python3
"""The two serious fixes of 0.26.0 that held only in part, command line
(fix check 0.26.0, 4 and 20; W5 is the window app's, gui_text_026k.py).

4   two drives on a disk with no serial number, one last read by a BRODALF
    older than partition table IDs: need, at-risk, status and drives say
    that they may be one disk, and need ends with 2, until it is plugged in.
20  a drive whose disk is there without its BRODALF folder does not count,
    and need, at-risk, status, drives and backup --plugged say so with the
    command that sets it up again; where the disk does not say which it is,
    they only ask; another disk at its folder says nothing.

Run as  cli_fixes_026k.py <brodalf-cli-hw> <empty work folder>
        --fixture=<cli_fixture> [N ...]
(POSIX only). With numbers, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c: BRODALF_TEST_HW gives each folder a disk
of its own.
"""
import json
import os
import shlex
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
FIXTURE = os.path.abspath([a for a in sys.argv[3:] if a.startswith("--fixture=")][0][10:])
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


def last_read_by_old(db, name):
    """The drive as a BRODALF before 0.26.0 left it: no partition table ID
    was read, which is not the same as a disk that has none."""
    sql = "UPDATE media_hardware SET disk_id=NULL, disk_tag=NULL WHERE media_id=(SELECT id FROM media WHERE label='%s')" % name
    p = subprocess.run([FIXTURE, "sql", db, sql], capture_output=True, text=True)
    if p.returncode:
        bad("%s: cannot age its row: %s" % (name, p.stderr))


def need(what, db, code, short):
    o, e = expect(code, what, "need", db, "--json")
    j = json.loads(o)
    if j.get("files_short", j.get("files_at_risk")) != short:
        bad("%s: %r files short, expected %d\n%s" % (what, j.get("files_short", j.get("files_at_risk")), short, o))
    return j


def two(tag):
    """Two drives, everything on both, nothing short."""
    b, r, db, ds = setup(tag, ("A", "B"))
    expect(0, tag + ": scan", "scan", db)
    expect(0, tag + ": back up", "backup", db, "--plugged")
    expect(0, tag + ": need before", "need", db)
    return b, r, db, ds


if want("4"):
    for tag, id1, id2, model2, doubt in (("4a", "gpt-1", "gpt-1", "", 1), ("4b", "gpt-1", "gpt-2", "", 1),
                                         ("4c", "", "", "", 0), ("4d", "gpt-1", "gpt-2", "Other", 0)):
        b, r, db, ds = setup(tag)
        q1, q2 = os.path.join(b, "Q1"), os.path.join(b, "Q2")
        os.makedirs(q1)
        os.makedirs(q2)
        HW[q1] = "||500000000000|VQ1%s|disk:5@1|%s" % (tag, id1)
        expect(0, tag + ": Q1", "drive", db, q1, "Q1")
        expect(0, tag + ": back up Q1", "backup", db, "Q1", "--scan")
        unplug(q1)
        last_read_by_old(db, "Q1")
        HW[q2] = "%s||500000000000|VQ2%s|disk:7@2|%s" % (model2, tag, id2)
        expect(0, tag + ": Q2", "drive", db, q2, "Q2")
        expect(None, tag + ": back up Q2", "backup", db, "Q2")
        says = 'drive "Q1" may be on the same disk as the drive "Q2"'
        if doubt:
            expect(2, tag + ": need", "need", db, any_=[says, "Plug it in"])
            expect(2, tag + ": at-risk", "at-risk", db, any_=says)
            expect(None, tag + ": status", "status", db, any_=says, out="may be on the same disk")
            expect(0, tag + ": drives", "drives", db, out='[may be on the same disk as the drive "Q2"')
            if need(tag + ": need --json", db, 2, 0).get("drives_maybe_one_disk") != 1:
                bad(tag + ": need --json does not count the drive that may share a disk")
        elif tag != "4c":
            expect(0, tag + ": need", "need", db, no_any="may be on the same disk")
        # Plugged in once, it is told for good, also when unplugged again.
        plug(q1)
        unplug(q2)
        expect(None, tag + ": need, Q1 back", "check", db, "Q1")
        unplug(q1)
        one = id1 == id2 and id1 and not model2
        expect(None, tag + ": told", "need", db, no_any="may be on the same disk")
        need(tag + ": need at the end", db, 2 if one else 0, 6 if one else 0)

if want("20"):
    # The disk says it is the drive's: wiped for sure.
    b, r, db, ds = two("20a")
    shutil.rmtree(os.path.join(ds["B"], "BRODALF"))
    says = 'drive "B" looks wiped'
    if need("20a: need --json", db, 2, 6).get("drives_wiped") != 1:
        bad("20a: need --json does not count the wiped drive")
    o, e = expect(2, "20a: need", "need", db, any_=says, out="set the wiped drive up again")
    expect(2, "20a: at-risk", "at-risk", db, any_=says, out="the wiped drive, once it is set up again", no_out="set up another drive")
    expect(None, "20a: status", "status", db, any_=says, out="it looks wiped")
    expect(0, "20a: drives", "drives", db, out="[looks wiped: its BRODALF folder is gone; its copies do not count]")
    expect(2, "20a: back up every drive", "backup", db, "--plugged", any_=says)
    # Found once, it stays so when it is unplugged.
    unplug(ds["B"])
    need("20a: unplugged", db, 2, 6)
    plug(ds["B"])
    hint = [l for l in o.split("\n") if l.strip().startswith("brodalf-cli drive ") and "--wiped" in l]
    if not hint:
        bad("20a: no command to set it up again\n" + e)
    else:
        expect(0, "20a: the printed command", *(shlex.split(hint[0].replace("<database>", db))[1:] + ["--yes"]))
        expect(None, "20a: set up again", "need", db, no_any="wiped")
        expect(0, "20a: back up to it", "backup", db, "--plugged", no_any="wiped")
        expect(0, "20a: need at the end", "need", db)
    # The folder comes back (it was only moved away): the copies count again.
    b, r, db, ds = two("20b")
    os.rename(os.path.join(ds["B"], "BRODALF"), os.path.join(b, "aside"))
    need("20b: gone", db, 2, 6)
    os.rename(os.path.join(b, "aside"), os.path.join(ds["B"], "BRODALF"))
    expect(0, "20b: back", "need", db, no_any="wiped")
    # A disk with nothing to tell it by, or no disk read at all (a mount
    # point with nothing mounted): asked, and its copies count.
    for tag, hw in (("20c", "||0|||"), ("20d", None)):
        b, r, db, ds = two(tag)
        shutil.rmtree(os.path.join(ds["B"], "BRODALF"))
        if hw is None:
            del HW[ds["B"]]
        else:
            HW[ds["B"]] = hw
        expect(0, tag + ": need", "need", db, any_=["where drive \"B\" was last seen", "--wiped"])
        expect(0, tag + ": backup --plugged", "backup", db, "--plugged", any_="where drive \"B\" was last seen")
        if need(tag + ": need --json", db, 0, 0).get("drives_maybe_wiped") != 1:
            bad(tag + ": need --json does not count the drive that may be wiped")
    # Another disk is at the folder it was last seen at.
    b, r, db, ds = two("20e")
    shutil.rmtree(os.path.join(ds["B"], "BRODALF"))
    disk(ds["B"], "20eOther")
    expect(0, "20e: need", "need", db, no_any="wiped")
    expect(0, "20e: back up every drive", "backup", db, "--plugged", no_any="wiped")
    # Its BRODALF folder under another name is no wipe.
    b, r, db, ds = two("20f")
    top = os.path.join(ds["B"], "BRODALF")
    inner = os.listdir(top)[0]
    if len(os.listdir(top)) == 1:
        os.rename(os.path.join(top, inner), os.path.join(top, inner + "-old"))
    expect(None, "20f: need", "need", db, no_any="looks wiped")
    # A drive marked lost says nothing.
    b, r, db, ds = two("20g")
    shutil.rmtree(os.path.join(ds["B"], "BRODALF"))
    expect(0, "20g: lost", "drive-lost", db, "B", "lost", "--yes")
    expect(2, "20g: need", "need", db, no_any="looks wiped")

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
