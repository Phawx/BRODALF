#!/usr/bin/env python3
"""Backing up beside names that are taken, restores (contents under another
name, a destination that is not there or goes away, attributes), and
versions told apart. Blocks: names, case, same, attrs, relative, nodest,
leftover, versions, nocopy, room.

Run as  r1_e3.py <brodalf-cli-hw> <empty work folder> [block ...]
(POSIX only). With names, only those blocks run. brodalf-cli-hw is the
command line with tests/hw_hook.c.
"""
import json
import os
import shutil
import signal
import stat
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


# ---- names: a folder named like a file's next version, and the other way round ------------------------
if want("names"):
    b, db, rs = setup("names", drives=("One",), copies=1)
    r = rs["R"]
    write(os.path.join(r, "plan"), "p1")
    write(os.path.join(r, "plan.v2", "notes.txt"), "n1")
    expect(0, "names: backup 1", "backup", db, "One", "--scan")
    write(os.path.join(r, "plan.v2", "notes.txt"), "n2 longer")
    expect(0, "names: backup 2", "backup", db, "One", "--scan")
    write(os.path.join(r, "plan"), "p2 longer")
    expect(0, "names: the file's v2 beside a folder of that name", "backup", db, "One", "--scan", out="1 copied",
           no_any=["left alone", "appeared"])
    expect(0, "names: nothing left", "backup", db, "One", any_="nothing new")
    b, db, rs = setup("names2", drives=("One",), copies=1)
    r = rs["R"]
    write(os.path.join(r, "plan"), "p1")
    write(os.path.join(r, "plan.v2", "a", "notes.txt"), "n1")
    expect(0, "names2: backup 1", "backup", db, "One", "--scan")
    write(os.path.join(r, "plan"), "p2 longer")
    expect(0, "names2: backup 2", "backup", db, "One", "--scan")
    for k in (2, 3):
        write(os.path.join(r, "plan.v2", "a", "notes.txt"), "n%d longer" % k * k)
        expect(0, "names2: a folder where the file's v2 is, %d" % k, "backup", db, "One", "--scan", out="1 copied",
               no_any="cannot create")
    expect(0, "names2: check", "check", db, "One")
    out = os.path.join(b, "out")
    expect(0, "names2: restore", "restore", db, out)
    if held(out) != held(r):
        bad("names2: restored %r" % held(out))
    # Both in one backup.
    b, db, rs = setup("names3", drives=("One",), copies=1)
    r = rs["R"]
    write(os.path.join(r, "plan"), "p1")
    write(os.path.join(r, "plan.v2", "notes.txt"), "n1")
    expect(0, "names3: backup 1", "backup", db, "One", "--scan")
    write(os.path.join(r, "plan"), "p2 longer, longer")
    write(os.path.join(r, "plan.v2", "notes.txt"), "n2 longer")
    expect(0, "names3: both changed", "backup", db, "One", "--scan", out="2 copied")

# ---- case: names that differ only in letter case, on a drive that ignores it (needs root) -------------
if want("case"):
    b, db, rs = setup("case", drives=("Two",), copies=1)
    r = rs["R"]
    img, fat = os.path.join(b, "fat.img"), os.path.join(b, "Fat")
    os.makedirs(fat)
    with open(img, "wb") as f:
        f.truncate(64 << 20)
    ok = os.geteuid() == 0 and shutil.which("mkfs.vfat") and \
        subprocess.run(["mkfs.vfat", img], capture_output=True).returncode == 0 and \
        subprocess.run(["mount", "-o", "loop,utf8", img, fat], capture_output=True).returncode == 0
    if not ok:
        print("case: no FAT volume can be mounted here, not run")
    else:
        try:
            disk(fat, "casefat")
            expect(0, "case: option", "option", db, "reserve_mb", "0")
            expect(0, "case: drive", "drive", db, fat, "Fat")
            for i, n in enumerate(("Makefile", "makefile", "MAKEFILE", "mAkefile", "a.h", "A.h")):
                write(os.path.join(r, "Case", n), "contents %d %s" % (i, "x" * i))
            write(os.path.join(r, "Case", "MAKEFILE"), "contents 0 ")
            expect(0, "case: all in one backup", "backup", db, "Fat", "--scan", out="9 copied",
                   no_any=["appeared", "does not know", "left alone"])
            write(os.path.join(r, "Case", "makefile"), "changed")
            write(os.path.join(r, "Case", "A.H"), "one more")
            expect(0, "case: one changed, one new", "backup", db, "Fat", "--scan", out="2 copied",
                   no_any=["appeared", "does not know", "left alone"])
            expect(0, "case: check", "check", db, "Fat")
            out = os.path.join(b, "out")
            expect(0, "case: restore", "restore", db, out)
            if held(out) != held(r):
                bad("case: restored %r" % sorted(held(out)))
        finally:
            subprocess.run(["umount", fat])

# ---- same: a file whose own copy is damaged comes back from the same contents under another name -------
if want("same"):
    b, db, rs = setup("same", drives=("One",), copies=1)
    r = rs["R"]
    write(os.path.join(r, "a.txt"), "the same words")
    write(os.path.join(r, "b.txt"), "the same words")
    expect(0, "same: backup", "backup", db, "One", "--scan")
    for d, _, fs in os.walk(os.path.join(b, "One")):
        if "a.txt" in fs:
            write(os.path.join(d, "a.txt"), "the same wordS")
    out = os.path.join(b, "out")
    expect(None, "same: restore", "restore", db, out, any_=["damaged", "R/b.txt, which has the same contents"], out=", 0 failed")
    if held(out).get("a.txt") != b"the same words":
        bad("same: a.txt not back: %r" % held(out))

# ---- attrs: permissions of files and folders -----------------------------------------------------------
if want("attrs"):
    b, db, rs = setup("attrs", drives=("One",), copies=1)
    r = rs["R"]
    write(os.path.join(r, "run.sh"), "#!/bin/sh")
    write(os.path.join(r, "secret", "key"), "k")
    write(os.path.join(r, "locked", "in", "f"), "f")
    os.makedirs(os.path.join(r, "empty"))
    modes = {"run.sh": 0o750, "secret/key": 0o400, "secret": 0o700, "empty": 0o711, "locked/in": 0o555, "locked": 0o500,
             "R000.txt": 0o664}
    for k, m in modes.items():
        os.chmod(os.path.join(r, k), m)
    expect(0, "attrs: backup", "backup", db, "One", "--scan")
    os.chmod(os.path.join(r, "run.sh"), 0o755)  # only the permissions changed
    modes["run.sh"] = 0o755
    expect(0, "attrs: scan", "scan", db)

    def modes_ok(what, top, names):
        for k in names:
            m = stat.S_IMODE(os.stat(os.path.join(top, k)).st_mode)
            if m != modes[k]:
                bad("attrs: %s: %s has %o, not %o" % (what, k, m, modes[k]))
    out = os.path.join(b, "out")
    expect(0, "attrs: restore", "restore", db, out)
    modes_ok("restore", out, modes)
    one = os.path.join(b, "one")
    expect(0, "attrs: restore-version", "restore-version", db, "R", "run.sh", "1", one)
    modes_ok("restore-version", one, ["run.sh"])
    # A folder that was there keeps its own.
    out = os.path.join(b, "out2")
    os.makedirs(os.path.join(out, "secret"))
    os.chmod(os.path.join(out, "secret"), 0o751)
    expect(0, "attrs: into folders that are there", "restore", db, out)
    if stat.S_IMODE(os.stat(os.path.join(out, "secret")).st_mode) != 0o751:
        bad("attrs: a folder that was there was changed")
    for d, ds, fs in os.walk(b):
        for n in ds:
            os.chmod(os.path.join(d, n), 0o755)

# ---- relative: a folder given by its name alone ---------------------------------------------------------
if want("relative"):
    b, db, rs = setup("relative", drives=("One",), copies=1)
    with open(os.path.join(rs["R"], "sparse.img"), "wb") as f:
        f.truncate(64 << 20)
        f.write(b"end")
    expect(0, "relative: backup", "backup", db, "One", "--scan")
    expect(0, "relative: restore", "restore", db, "out-by-name")
    st = os.stat(os.path.join(WORK, "out-by-name", "sparse.img"))
    if st.st_blocks * 512 > 8 << 20:
        bad("relative: the holes were lost: %d bytes" % (st.st_blocks * 512))
    SPACE[WORK] = 1000
    expect(None, "relative: room", "restore", db, "out-by-name2", err="is free there")
    SPACE.clear()

# ---- nodest: a destination that cannot be made is said once ----------------------------------------------
if want("nodest"):
    b, db, rs = setup("nodest", drives=("One",), copies=1)
    expect(0, "nodest: backup", "backup", db, "One", "--scan")
    o, e = expect(1, "nodest: restore", "restore", db, "/proc/no-such/out", err="cannot be made", no_any="cannot write")
    if (o + e).count("/proc/no-such/out") > 3:
        bad("nodest: said more than once\n" + o + e)

# ---- leftover: the destination goes away in the middle ---------------------------------------------------
if want("leftover"):
    b, db, rs = setup("leftover", drives=("One",), copies=1)
    fill(os.path.join(rs["R"], "many"), 3000, size=20000)
    expect(0, "leftover: backup", "backup", db, "One", "--scan")
    out = os.path.join(b, "disk", "out")
    env = dict(ENV)
    env["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
    p = subprocess.Popen([CLI, "restore", db, out], cwd=WORK, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True)
    t = time.time()
    while p.poll() is None and time.time() - t < 60 and not any(f.endswith("-tmp") for f in held(out)):
        time.sleep(0.005)
    p.send_signal(signal.SIGSTOP)
    os.rename(os.path.join(b, "disk"), os.path.join(b, "gone"))  # unplugged
    p.send_signal(signal.SIGCONT)
    o, e = p.communicate(timeout=120)
    if p.returncode != 1 or "was unplugged, so the restore stopped" not in e or "cannot write" in o + e:
        bad("leftover: exit %d\n%s\n%s" % (p.returncode, o[-1500:], e[-1500:]))
    if os.path.exists(os.path.join(b, "disk")):
        bad("leftover: the restore went on where the disk had been")
    os.rename(os.path.join(b, "gone"), os.path.join(b, "disk"))
    write(os.path.join(out, "many", "f000.txt.brodalf-tmp"), "half")
    write(os.path.join(out, "mine.brodalf-tmp"), "not of a file it knows")
    expect(0, "leftover: again", "restore", db, out, any_="half-written file")
    want_ = held(rs["R"])
    want_["mine.brodalf-tmp"] = b"not of a file it knows"
    if held(out) != want_:
        bad("leftover: left there %r" % sorted(set(held(out)) ^ set(want_)))

# ---- versions: each with its dates ----------------------------------------------------------------------
if want("versions"):
    b, db, rs = setup("versions", drives=("One",), copies=1)
    p = os.path.join(rs["R"], "doc.txt")
    write(p, "one")
    os.utime(p, (1600000000, 1600000000))
    expect(0, "versions: backup", "backup", db, "One", "--scan")
    write(p, "two")
    os.utime(p, (1650000000, 1650000000))
    expect(0, "versions: backup 2", "backup", db, "One", "--scan")
    day = [time.strftime("%Y-%m-%d %H:%M", time.localtime(t)) for t in (1600000000, 1650000000)]
    expect(0, "versions: dates", "versions", db, "R", "doc.txt", out=["modified " + day[0], "modified " + day[1], "found "])

# ---- accepted: an old damaged copy, accepted, is no problem any more ----------------------------------------
if want("accepted"):
    b, db, rs = setup("accepted", drives=("One",), copies=1)
    write(os.path.join(rs["R"], "r.txt"), "version one")
    expect(0, "accepted: backup", "backup", db, "One", "--scan")
    write(os.path.join(rs["R"], "r.txt"), "version two, longer")
    expect(0, "accepted: backup 2", "backup", db, "One", "--scan")
    for d, _, fs in os.walk(os.path.join(b, "One")):
        if "r.txt" in fs:
            write(os.path.join(d, "r.txt"), "version onE")
    expect(2, "accepted: check", "check", db, "One", out="--accept-old")
    expect(0, "accepted: accept", "check", db, "One", "--accept-old")
    for i in range(2):
        expect(0, "accepted: check again %d" % i, "check", db, "One", out=["0 damaged, 0 missing", "as accepted before"],
               no_any=["writes it again", "damaged on drive"])
    for d, _, fs in os.walk(os.path.join(b, "One")):
        if "r.txt" in fs:
            write(os.path.join(d, "r.txt"), "version one")
    expect(0, "accepted: good again", "check", db, "One", no_any="accepted")
    for d, _, fs in os.walk(os.path.join(b, "One")):
        if "r.txt" in fs:
            write(os.path.join(d, "r.txt"), "version onE")
    expect(2, "accepted: bad again is told", "check", db, "One", out="1 damaged")

# ---- nocopy: files never backed up are named by a restore -------------------------------------------------
if want("nocopy"):
    b, db, rs = setup("nocopy", drives=("One",), copies=1)
    expect(0, "nocopy: backup", "backup", db, "One", "--scan")
    fill(os.path.join(rs["R"], "new"), 30)
    expect(0, "nocopy: scan", "scan", db)
    o, e = expect(2, "nocopy: restore", "restore", db, os.path.join(b, "out"), out="30 never backed up")
    if (o + e).count("was never backed up, so it was not restored") != 20 or "10 more were not restored" not in o + e:
        bad("nocopy: not named\n" + o + e)

# ---- room: a drive that is not full is not called full ----------------------------------------------------
if want("room"):
    b, db, rs = setup("room", drives=("One",), copies=1)
    with open(os.path.join(rs["R"], "big"), "wb") as f:
        f.write(b"x" * 3000000)
    expect(0, "room: option", "option", db, "reserve_mb", "0")
    SPACE[os.path.join(b, "One")] = 2000000
    expect(2, "room: backup", "backup", db, "One", "--scan", any_="this drive has no room for it", no_any="is full")
    SPACE.clear()

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
