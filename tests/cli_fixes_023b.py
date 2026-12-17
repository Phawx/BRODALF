#!/usr/bin/env python3
"""Family B of the 0.23.0 full pass (counting copies and space), the command
line's side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023b.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [Uxx ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: what each
folder's disk says about itself comes from BRODALF_TEST_HW.
"""
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
ONLY = sys.argv[4:]  # run only these blocks (U numbers), for working on one
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
ENV = dict(os.environ)
for k in ("BRODALF_PASSPHRASE", "BRODALF_NEW_PASSPHRASE", "BRODALF_RECOVERY_KEY", "BRODALF_TEST_HW"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}  # folder -> (model, serial, bytes, volume serial, disk now), for brodalf-cli-hw


def run(*args, env=None, hw=None, stdin=None):
    if hw is None:
        hw = bool(HW)  # a block that says what its disks are runs the hooked build throughout
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e,
                       stdin=subprocess.DEVNULL if stdin is None else None, input=stdin,
                       capture_output=True, text=True, timeout=120)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=None, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
    if code is not None and rc != code and not (isinstance(code, tuple) and rc in code):
        bad("%s: exit %d, expected %s\n%s%s" % (what, rc, code, o, e))
    for want, got, name in ((out, o, "stdout"), (err, e, "stderr"), (any_, o + e, "output")):
        for w in ([want] if isinstance(want, str) else (want or [])):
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


def want(block):
    return not ONLY or block in ONLY


def fresh(name, files=3):
    """A folder of its own with a database over a few files: (db, base)."""
    base = os.path.join(WORK, name)
    os.makedirs(base)
    src = os.path.join(base, "src")
    for i in range(files):
        write(os.path.join(src, "f%d.txt" % i), ("file %d of %s " % (i, name)) * 200)
    db = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", db, src)
    expect(0, name + ": scan", "scan", db)
    return db, base


def folder(base, name):
    p = os.path.join(base, name)
    os.makedirs(p, exist_ok=True)
    return p


def id_file(db_base, drive):
    """The drive ID file in drive (one database per base)."""
    top = os.path.join(drive, "BRODALF")
    for d in os.listdir(top):
        p = os.path.join(top, d, "BRODALF.media")
        if os.path.exists(p) or os.path.isdir(os.path.join(top, d)):
            return p
    return None


def disks(*folders):
    """Each folder on a disk of its own, with a serial number of its own."""
    for p in folders:
        n = 200 + len(HW)
        HW[p] = ("Test disk", "SN%d" % n, 500000000000, "VS-%04d" % n, "blk:8:%d" % n)


def json_out(*args, hw=None):
    import json
    rc, o, e = run(*args, "--json", hw=hw)
    try:
        return json.loads(o)
    except ValueError:
        bad("%s: not JSON\n%s%s" % (args, o, e))
        return None



def roots(name, *names, files=3):
    """A database over several roots (each a folder of its own under base): (db, base, {name: folder})."""
    base = os.path.join(WORK, name)
    os.makedirs(base)
    made = {}
    for r in names:
        made[r] = os.path.join(base, r)
        for i in range(files):
            write(os.path.join(made[r], "f%d.txt" % i), ("file %d of %s/%s " % (i, name, r)) * 200)
    db = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", db, *[made[r] for r in names])
    return db, base, made


# ---- U10: a drive on one root's disk counts for the other roots' files ------------------------------
if want("U10"):
    db, base, r = roots("u10", "Documents", "Projects")
    d = folder(base, "drive")
    disks(r["Documents"])
    HW[d] = HW[r["Projects"]] = ("Ext disk", "SNEXT10", 500000000000, "VS-EXT1", "blk:8:99")
    expect(0, "U10: scan", "scan", db)
    expect(0, "U10: goal of one copy", "target", db, "1", "1")
    expect(0, "U10: set up the drive", "drive", db, d, "Ext", any_="your files in Projects")
    expect(None, "U10: back up", "backup", db, "Ext")
    j = json_out("need", db)
    if j and j.get("files_at_risk") != 3:
        bad("U10: need counts %r files short, expected Projects' 3 only" % j.get("files_at_risk"))
    expect(None, "U10: drives names the root", "drives", db, out="on the same disk as your files in Projects")
    expect(0, "U10: stop Projects", "root-stop", db, "Projects")
    j = json_out("need", db)
    if j and j.get("files_at_risk") != 0:
        bad("U10: after root-stop, need counts %r files short, expected 0" % j.get("files_at_risk"))
    expect(None, "U10: drives no longer tags it", "drives", db, no_out="same disk as your files")
    HW.clear()

# ---- U32: export's "On drives" counts by disk and only copies that count ----------------------------
if want("U32"):
    import csv
    db, base, r = roots("u32", "Docs")
    a1, a2, b = folder(base, "a1"), folder(base, "a2"), folder(base, "b")
    disks(r["Docs"], b)
    HW[a1] = HW[a2] = ("Duo disk", "SNDUO32", 500000000000, "VS-DUO3", "blk:8:77")
    expect(0, "U32: scan", "scan", db)
    for p, n in ((a1, "A one"), (a2, "A two"), (b, "Bee")):
        expect(0, "U32: set up " + n, "drive", db, p, n)
        expect(None, "U32: back up to " + n, "backup", db, n)

    def on_drives():
        out = os.path.join(base, "list.csv")
        if os.path.exists(out):
            os.remove(out)
        expect(0, "U32: export", "export", db, out)
        with open(out, encoding="utf-8-sig") as f:
            rows = list(csv.reader(f))
        return [(row[-1], row[-2]) for row in rows[1:]]

    got = on_drives()
    if not got or any(c != "2" for c, _ in got):
        bad("U32: two folders on one disk and one other drive should be 2, got %r" % got)
    expect(0, "U32: Bee is broken", "drive-lost", db, "Bee", "broken", "--yes")
    got = on_drives()
    if not got or any(c != "1" for c, _ in got) or any("Bee" in l for _, l in got):
        bad("U32: with Bee broken, the count should be 1 and Bee not listed, got %r" % got)
    HW.clear()


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
