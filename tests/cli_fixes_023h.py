#!/usr/bin/env python3
"""Family H of the 0.23.0 full pass (window app views disagreeing), what the
engine and the command line give the window app: each block names the
finding (Uxx) it checks.

Run as  cli_fixes_023h.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [Uxx ...]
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



def tree_lines(db, *drives):
    args = ["tree", db]
    for d in drives:
        args += ["--drive", d]
    rc, o, e = run(*args)
    return o + e


def line_of(text, name):
    for l in text.splitlines():
        if l.strip().startswith(name) or (" " + name) in l:
            return l
    return ""


# ---- U42: a file only an extra place holds is not "available" -----------------------------------------
if want("U42"):
    db, base, r = roots("u42", "Docs")
    d, p = folder(base, "D"), folder(base, "Dropbox")
    disks(r["Docs"], d, p)
    expect(0, "U42: scan", "scan", db)
    expect(0, "U42: set up the drive", "drive", db, d, "Disk")
    expect(None, "U42: back up the drive", "backup", db, "Disk")
    expect(0, "U42: star Docs", "star", db, "Docs")
    expect(0, "U42: add the extra place", "place", db, p, "Dropbox folder on this PC")
    write(os.path.join(r["Docs"], "f0.txt"), "changed since the backup " * 40)
    expect(0, "U42: scan the change", "scan", db)
    expect(None, "U42: back up to the extra place only", "backup", db, "Dropbox folder on this PC")
    t = tree_lines(db, d)
    l = line_of(t, "f0.txt")
    if "only in an extra place" not in l:
        bad("U42: tree should say f0.txt is only in an extra place:\n" + t)
    l1 = line_of(t, "f1.txt")
    if "[" in l1:
        bad("U42: f1.txt is on the plugged-in drive, tree should call it available:\n" + t)
    rc, o, e = run("search", db, "f0", "--drive", d, "--json")
    if '"available"' in o or "only in an extra place" not in o:
        bad("U42: search should not call f0.txt available:\n" + o + e)
    HW.clear()

# ---- U116: a folder whose files all changed is not "backed up, drive not plugged in" -----------------
if want("U116"):
    base = os.path.join(WORK, "u116")
    src = os.path.join(base, "R")
    for i in range(10):
        write(os.path.join(src, "Documents", "d%d.txt" % i), ("doc %d " % i) * 100)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U116: new", "new", db, src)
    expect(0, "U116: scan", "scan", db)
    a, b = folder(base, "A"), folder(base, "B")
    disks(src, a, b)
    expect(0, "U116: set up A", "drive", db, a, "Ash")
    expect(0, "U116: set up B", "drive", db, b, "Birch")
    expect(None, "U116: back up A", "backup", db, "Ash")
    expect(None, "U116: back up B", "backup", db, "Birch")
    for i in range(10):
        write(os.path.join(src, "Documents", "d%d.txt" % i), ("rewritten %d " % i) * 120)
    expect(0, "U116: scan the change", "scan", db)
    t = tree_lines(db, a, b)
    l = line_of(t, "Documents")
    if "offline" in l or "older version" not in l:
        bad("U116: the folder should read as having older versions on a plugged-in drive:\n" + t)
    rc, o, e = run("search", db, "Documents", "--drive", a, "--drive", b, "--json")
    if '"offline"' in o:
        bad("U116: search calls the folder offline:\n" + o)
    HW.clear()

# ---- U213: a drive whose test data waits is not offered to back up to ---------------------------------
if want("U213"):
    db, base, r = roots("u213", "Docs")
    expect(0, "U213: scan", "scan", db)
    expect(0, "U213: goal of one copy", "target", db, "1")
    a, b = folder(base, "A"), folder(base, "B")
    disks(r["Docs"], a, b)
    expect(0, "U213: set up Main", "drive", db, a, "Main")
    expect(None, "U213: back up Main", "backup", db, "Main")
    expect(0, "U213: set up Tested", "drive", db, b, "Tested")
    write(os.path.join(r["Docs"], "new.txt"), "at risk " * 50)
    expect(0, "U213: scan the new file", "scan", db)
    T = {"BRODALF_TEST_FREE": "262144"}
    expect(0, "U213: test write", "drive-test", db, "Tested", "write", "--yes", env=T)
    rc, o, e = run("at-risk", db)
    block = o.split("back up to these next", 1)[1] if "back up to these next" in o else ""
    if "Tested" in block.split("\n\n")[0]:
        bad("U213: at-risk offers Tested, whose test data waits:\n" + o + e)
    j = json_out("at-risk", db)
    if j and "Tested" in str(j.get("helpers", j.get("help", ""))):
        bad("U213: at-risk --json offers Tested: %r" % j)
    expect(None, "U213: preview says nothing goes there", "preview", db, "Tested", no_out="to copy:")
    HW.clear()


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
