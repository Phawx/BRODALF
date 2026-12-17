#!/usr/bin/env python3
"""Family L of the 0.23.0 full pass (round 2: counts and wording), the command
line's side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023l.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [Uxx ...]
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
SHIM = next((a.split("=", 1)[1] for a in sys.argv[4:] if a.startswith("--shim=")), None)  # tests/no_dir_flush.c
ONLY = [a for a in sys.argv[4:] if not a.startswith("--")]  # run only these blocks (U numbers), for working on one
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
SPACE = {}  # folder -> size in bytes: a small disk of its own (BRODALF_TEST_SPACE)


def run(*args, env=None, hw=None, stdin=None):
    if hw is None:
        hw = True  # the hooked build throughout: a folder not listed says nothing about its disk
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % (k, "|".join(str(x) for x in v)) for k, v in HW.items())
        e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % (k, v) for k, v in SPACE.items())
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



MB = 1024 * 1024


def blob(path, size):
    """A file of size bytes that does not compress."""
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(os.urandom(size))


def held(folder):
    """Bytes the files under folder take, as the space hook counts them."""
    total = 0
    for dirpath, dirs, files in os.walk(folder):
        for n in dirs + files:
            st = os.lstat(os.path.join(dirpath, n))
            total += st.st_blocks * 512
    return total + os.lstat(folder).st_blocks * 512


def kept_free(db, drive_name):
    """What a backup keeps free on the drive (preview's reserve_bytes)."""
    j = json_out("preview", db, drive_name)
    return j.get("reserve_bytes", 0) if j else 0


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

# ---- U61: pending marks each file the next backup will not copy (text and JSON) -------------------
if want("U61"):
    base = os.path.join(WORK, "u61")
    src = os.path.join(base, "R")
    blob(os.path.join(src, "a.raw"), 1 * MB)
    blob(os.path.join(src, "b.raw"), 3 * MB)
    blob(os.path.join(src, "c.raw"), 4 * MB)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U61: new", "new", db, src)
    expect(0, "U61: scan", "scan", db)
    expect(0, "U61: keep 1 MB free", "option", db, "reserve_mb", "1")
    d = folder(base, "D")
    SPACE[d] = 1 << 40
    expect(0, "U61: set up D", "drive", db, d, "Dee")
    SPACE[d] = held(d) + kept_free(db, "Dee") + 4 * MB + MB // 2  # a and b fit, c does not
    o, _ = expect(None, "U61: pending marks the file that will not fit", "pending", db, d)
    lines = {l.split()[0]: l for l in o.splitlines() if l.startswith("  R/")}
    if "will not fit" not in lines.get("R/c.raw", ""):
        bad("U61: c.raw is not marked as not fitting\n" + o)
    for n in ("R/a.raw", "R/b.raw"):
        if n not in lines or "not copied" in lines[n]:
            bad("U61: %s should be listed unmarked\n%s" % (n, o))
    j = json_out("pending", db, d)
    marks = {f["path"]: (f.get("wont_fit"), f.get("over_limit")) for f in (j or {}).get("files", [])}
    if marks.get("c.raw") != (True, False) or marks.get("a.raw") != (False, False) or marks.get("b.raw") != (False, False):
        bad("U61: JSON marks %r" % marks)
    SPACE.clear()
    # An extra place with a limit: the starred file past it is marked.
    db2 = os.path.join(base, "p.brodalf")
    expect(0, "U61: new p", "new", db2, src)
    expect(0, "U61: scan p", "scan", db2)
    for n in ("a.raw", "b.raw", "c.raw"):
        expect(0, "U61: star " + n, "star", db2, "R", n)
    pl = folder(base, "P")
    expect(0, "U61: place", "place", db2, pl, "Shelf in the cupboard")
    expect(0, "U61: limit", "place-limit", db2, "Shelf in the cupboard", "6MB")
    o, _ = expect(None, "U61: pending marks the file past the limit", "pending", db2, "Shelf in the cupboard")
    lines = {l.split()[0]: l for l in o.splitlines() if l.startswith("  R/")}
    if "over the limit" not in lines.get("R/c.raw", ""):
        bad("U61: c.raw is not marked as over the limit\n" + o)
    if "not copied" in lines.get("R/a.raw", "x not copied"):
        bad("U61: a.raw should be listed unmarked\n" + o)
    j = json_out("pending", db2, "Shelf in the cupboard")
    marks = {f["path"]: f.get("over_limit") for f in (j or {}).get("files", [])}
    if marks.get("c.raw") is not True or marks.get("a.raw") is not False:
        bad("U61: JSON over_limit marks %r" % marks)



# ---- U84: a restored file the disk did not confirm is said to be back, not "could not be written" --
if want("U84") and SHIM:
    db, base = fresh("u84", files=2)
    d = folder(base, "D")
    expect(0, "U84: drive", "drive", db, d, "Dee")
    expect(0, "U84: back up", "backup", db, "Dee")
    dest = folder(base, "back")
    o, e = expect(2, "U84: restore where the disk does not confirm", "restore", db, dest, "--drive", "Dee",
                  env={"LD_PRELOAD": SHIM, "NO_DIR_FLUSH": dest},
                  any_=["is back, but the disk did not confirm that it lasts", "2 files are back, but the disk did not confirm"],
                  no_any=["could not be written", "not be written where"])
    j = json_out("restore", db, folder(base, "back2"), "--drive", "Dee")
    if j is not None and j.get("files_not_confirmed") != 0:
        bad("U84: files_not_confirmed %r with a disk that confirms" % j.get("files_not_confirmed"))



# ---- U74: a drive whose folder is there but empty (its disk gone) is "not plugged in" ----------------
if want("U74"):
    db, base = fresh("u74", files=2)
    da, dd = folder(base, "A"), folder(base, "D")
    expect(0, "U74: drive Alpha", "drive", db, da, "Alpha")
    expect(0, "U74: drive Delta", "drive", db, dd, "Delta")
    expect(0, "U74: back up to both", "backup", db, "Alpha", "Delta")
    os.rename(dd, dd + "-away")
    os.makedirs(dd)  # the mount folder, left empty
    expect(0, "U74: recover with Delta's folder empty", "recover", da, os.path.join(base, "r.brodalf"),
           any_='Not looked at, as it is not plugged in: "Delta"')


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
