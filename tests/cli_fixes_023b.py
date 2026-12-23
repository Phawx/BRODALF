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

# ---- U106: a drive with room for the one short file gets it, not more copies of the others ---------
if want("U106"):
    base = os.path.join(WORK, "u106")
    src = os.path.join(base, "R")
    blob(os.path.join(src, "a_small.jpg"), 1 * MB)
    blob(os.path.join(src, "b_mid.cr3"), 3 * MB)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U106: new", "new", db, src)
    expect(0, "U106: scan", "scan", db)
    expect(0, "U106: keep 1 MB free", "option", db, "reserve_mb", "1")
    x, y, z = folder(base, "X"), folder(base, "Y"), folder(base, "Z")
    for p, n in ((x, "X"), (y, "Y")):
        expect(0, "U106: set up " + n, "drive", db, p, n)
        expect(None, "U106: back up to " + n, "backup", db, n)
    # Y is full: room for a and b, not for c.
    SPACE[y] = held(y) + kept_free(db, "Y") + 2 * MB
    blob(os.path.join(src, "c_big.cr3"), 4 * MB)
    expect(0, "U106: scan c", "scan", db)
    expect(None, "U106: back up c to X", "backup", db, "X")
    SPACE[z] = 1 << 40
    expect(0, "U106: set up Z", "drive", db, z, "Z")
    # Z has room for c_big alone (4.5 MB past what is kept free), not for a and b before it.
    SPACE[z] = held(z) + kept_free(db, "Z") + 4 * MB + MB // 2
    j = json_out("need", db)
    h = (j or {}).get("plug_in") or {}
    if h.get("drive") != "Z" or h.get("files") != 1 or not h.get("fits"):
        bad("U106: need should name Z, with room for the 1 short file: %r" % j)
    expect(None, "U106: back up to Z", "backup", db, "Z")
    if not os.path.exists(os.path.join(z, "BRODALF")) or not any("c_big.cr3" in f for _, _, fs in os.walk(z) for f in fs):
        bad("U106: c_big was not copied to Z")
    expect(0, "U106: nothing short after it", "need", db)
    SPACE.clear()


# ---- U110: what the named drive leaves short, and drives the goal still asks for -------------------
if want("U110"):
    base = os.path.join(WORK, "u110")
    src = os.path.join(base, "R")
    blob(os.path.join(src, "small.jpg"), 1 * MB)
    blob(os.path.join(src, "huge.raw"), 6 * MB)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U110: new", "new", db, src)
    expect(0, "U110: scan", "scan", db)
    expect(0, "U110: keep 1 MB free", "option", db, "reserve_mb", "1")
    expect(0, "U110: goal of one copy", "target", db, "1")
    a = folder(base, "A")
    SPACE[a] = 1 << 40
    expect(0, "U110: set up A", "drive", db, a, "A")
    SPACE[a] = held(a) + kept_free(db, "A") + 3 * MB
    o, _ = expect(2, "U110: need names A and says one file has no drive with room", "need", db,
                  out=['"A"', "1 file no drive of yours has the room for"])
    expect(0, "U110: goal of three copies is taken, with a note", "target", db, "3",
           any_="only 1 of your drives counts")
    expect(2, "U110: need says two more drives are needed", "need", db, out="set up 2 drives more")
    j = json_out("need", db)
    if not j or j.get("drives_more_needed") != 2 or j.get("files_no_room") != 1:
        bad("U110: need --json: %r" % j)
    SPACE.clear()


# ---- U179: the goal's places are always its copies ---------------------------------------------------
if want("U179"):
    db, base, r = roots("u179", "Docs")
    expect(1, "U179: target 2 1 is refused", "target", db, "2", "1", err="always in 2 places")
    expect(0, "U179: target 2 2 is taken", "target", db, "2", "2", out="in 2 different places")
    expect(0, "U179: target 3 alone is taken", "target", db, "3", out="3 copies of every file, in 3 different places")


# ---- U11: files of a root that waits for its disk send no one to a drive ---------------------------
if want("U11"):
    base = os.path.join(WORK, "u11")
    r = {"Docs": os.path.join(base, "Docs"), "Family": os.path.join(base, "share", "Family")}
    for k, v in r.items():
        for i in range(3):
            write(os.path.join(v, "f%d.txt" % i), ("%s %d " % (k, i)) * 100)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U11: new", "new", db, r["Docs"], r["Family"])
    d = folder(base, "drive")
    expect(0, "U11: scan", "scan", db)
    expect(0, "U11: goal of one copy", "target", db, "1")
    expect(0, "U11: set up the drive", "drive", db, d, "Blue")
    expect(None, "U11: back up Docs and Family", "backup", db, "Blue")
    expect(0, "U11: Family waits for its disk", "wait", db, "Family", "on")
    for i in range(3):
        write(os.path.join(r["Family"], "new%d.txt" % i), "new file %d " % i * 50)
    expect(0, "U11: scan the new files", "scan", db)
    share = os.path.join(base, "share")
    moved = share + ".away"
    os.rename(share, moved)  # the share is unmounted
    o, _ = expect(0, "U11: need names no drive for them", "need", db, out="wait for it", no_out="backup <database>")
    if 'brodalf-cli backup' in o:
        bad("U11: need prints a backup for files that wait for their disk\n" + o)
    os.rename(moved, share)

# ---- U06: need never names a drive on a RAM disk; drives and status say what it is ------------------
if want("U06"):
    shm = "/dev/shm"
    import ctypes  # noqa: F401  (statfs is read by the program itself)
    if os.path.isdir(shm) and os.access(shm, os.W_OK) and subprocess.run(["stat", "-f", "-c", "%T", shm], capture_output=True,
                                                                         text=True).stdout.strip() in ("tmpfs", "ramfs"):
        db, base, r = roots("u06", "Docs")
        expect(0, "U06: scan", "scan", db)
        ram = os.path.join(shm, "brodalf-u06-%d" % os.getpid())
        os.makedirs(ram)
        try:
            expect(0, "U06: a RAM disk drive", "drive", db, ram, "Ram")
            j = json_out("need", db)
            if j and (j.get("plug_in") or {}).get("drive") == "Ram":
                bad("U06: need names the RAM disk drive: %r" % j)
            expect(None, "U06: drives says it is a RAM disk", "drives", db, out="on a RAM disk")
            expect(None, "U06: status says it is a RAM disk", "status", db, "Ram", out="on a RAM disk")
        finally:
            shutil.rmtree(ram, ignore_errors=True)


# ---- U07: a drive with room past what is kept free, but too little for any file, gets nothing ------
if want("U07"):
    base = os.path.join(WORK, "u07")
    src = os.path.join(base, "R")
    blob(os.path.join(src, "a.raw"), 2 * MB)
    blob(os.path.join(src, "b.raw"), 3 * MB)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U07: new", "new", db, src)
    expect(0, "U07: scan", "scan", db)
    expect(0, "U07: keep 1 MB free", "option", db, "reserve_mb", "1")
    expect(0, "U07: goal of one copy", "target", db, "1")
    t = folder(base, "T")
    SPACE[t] = 1 << 40
    expect(0, "U07: set up T", "drive", db, t, "T")
    SPACE[t] = held(t) + kept_free(db, "T") + MB // 2  # half a megabyte past what is kept free
    j = json_out("preview", db, "T")
    if not j or not j.get("nothing_fits") or not j.get("no_file_fits") or j.get("files_wont_fit") != 2:
        bad("U07: preview --json should say no file fits: %r" % j)
    expect(None, "U07: preview says no file fits", "preview", db, "T", out="too little for any of the files")
    j = json_out("need", db)
    if j and (j.get("plug_in") or {}).get("drive") == "T":
        bad("U07: need names T, where no file fits: %r" % j)
    expect(None, "U07: pending says nothing is copied", "pending", db, "T", out='The next backup to "T" copies nothing',
           no_out=["a.raw", "  nothing"])
    SPACE.clear()


# ---- U61: preview and the backup count what does not fit alike; pending names the drive -----------
if want("U61"):
    import re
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
    o, _ = expect(None, "U61: preview counts the file that will not fit", "preview", db, "Dee",
                  out="1 file (4 MB) will not fit")
    expect(None, "U61: pending names the drive and the file that waits", "pending", db, d,
           out=['The next backup to "Dee" copies:', "of those, 1 file (4 MB) will not fit"])
    o, e = expect(None, "U61: backup says the same", "backup", db, "Dee", any_="1 file (4 MB) did not fit")
    SPACE.clear()


# ---- U50: need and preview read one free space for a plugged-in drive, and show the setting --------
if want("U50"):
    base = os.path.join(WORK, "u50")
    src = os.path.join(base, "R")
    blob(os.path.join(src, "a.raw"), 2 * MB)
    db = os.path.join(base, "c.brodalf")
    expect(0, "U50: new", "new", db, src)
    expect(0, "U50: scan", "scan", db)
    expect(0, "U50: keep 3 MB free", "option", db, "reserve_mb", "3")
    expect(0, "U50: goal of one copy", "target", db, "1")
    d = folder(base, "D")
    SPACE[d] = 1 << 40
    expect(0, "U50: set up D", "drive", db, d, "Dee")
    SPACE[d] = held(d) + 200 * MB  # changed since BRODALF last looked
    jp = json_out("preview", db, "Dee")
    jn = json_out("need", db)
    pf = (jp or {}).get("free_bytes")
    nf = ((jn or {}).get("plug_in") or {}).get("free_bytes")
    if pf is None or pf != nf:
        bad("U50: preview free %r, need free %r" % (pf, nf))
    if (jp or {}).get("reserve_setting_bytes") != 3 * MB:
        bad("U50: preview's reserve_setting_bytes is %r, expected the 3 MB setting" % (jp or {}).get("reserve_setting_bytes"))
    expect(None, "U50: preview shows the setting", "preview", db, "Dee", out="3 MB (reserve_mb)")
    SPACE.clear()


# ---- U19: a file with holes is weighed by its data on plain drives that keep holes -----------------
if want("U19"):
    base = os.path.join(WORK, "u19")
    src = os.path.join(base, "R")
    os.makedirs(src)
    vm = os.path.join(src, "vm.img")
    with open(vm, "wb") as f:  # 40 MB long, 2 MB of data: the rest is a hole
        f.write(os.urandom(2 * MB))
        f.truncate(40 * MB)
    db = os.path.join(base, "c.brodalf")
    PW = {"BRODALF_PASSPHRASE": "u19 test passphrase", "BRODALF_NEW_PASSPHRASE": "u19 test passphrase"}
    expect(0, "U19: new", "new", db, src)
    expect(0, "U19: scan", "scan", db)
    expect(0, "U19: keep 1 MB free", "option", db, "reserve_mb", "1")
    expect(0, "U19: goal of one copy", "target", db, "1")
    expect(0, "U19: passphrase", "passphrase", db, env=PW)
    pl, en = folder(base, "P"), folder(base, "E")
    SPACE[pl] = SPACE[en] = 20 * MB  # each drive smaller than the file's length, bigger than its data
    expect(0, "U19: plain drive", "drive", db, pl, "Plain")
    expect(0, "U19: encrypted drive", "drive", db, en, "Sealed", "--encrypt", env=PW)
    j = json_out("need", db)
    h = (j or {}).get("plug_in") or {}
    if h.get("drive") != "Plain" or not h.get("fits"):
        bad("U19: need should name Plain, with room for the file: %r" % j)
    o, e = expect(None, "U19: the encrypted drive cannot take it", "backup", db, "Sealed", env=PW,
                  no_any=["bigger than every backup drive", "brodalf skip"])
    expect(None, "U19: the plain drive takes it", "backup", db, "Plain", no_any="bigger than every backup drive")
    expect(0, "U19: nothing short after it", "need", db)
    SPACE.clear()


# ---- U114: a failed-test drive: preview and pending say nothing goes there; backup names it, exit 2 ---
if want("U114"):
    db, base, r = roots("u114", "Docs")
    expect(0, "U114: scan", "scan", db)
    expect(0, "U114: goal of one copy", "target", db, "1")
    a, b = folder(base, "A"), folder(base, "B")
    disks(r["Docs"], a, b)
    expect(0, "U114: set up Dogwood", "drive", db, a, "Dogwood")
    expect(0, "U114: set up Elm", "drive", db, b, "Elm")
    T = {"BRODALF_TEST_FREE": "262144"}
    expect(0, "U114: test write", "drive-test", db, "Dogwood", "write", "--yes", env=T)
    tdir = [os.path.join(a, "BRODALF", n) for n in os.listdir(os.path.join(a, "BRODALF")) if n.endswith("-drive-test")][0]
    with open(os.path.join(tdir, sorted(os.listdir(tdir))[0]), "r+b") as f:
        f.write(b"\0" * 4096)
    expect(None, "U114: test read fails", "drive-test", db, "Dogwood", "read", env=T)
    j = json_out("preview", db, "Dogwood")
    if not j or j.get("files_to_copy") != 0 or "drive test" not in (j.get("refused") or ""):
        bad("U114: preview --json of the failed drive: %r" % j)
    expect(None, "U114: preview says nothing goes there", "preview", db, "Dogwood", out="nothing is backed up to Dogwood",
           no_out="to copy:")
    expect(None, "U114: pending lists nothing", "pending", db, "Dogwood", out='The next backup to "Dogwood" copies nothing',
           no_out="f0.txt")
    expect(2, "U114: backup to it names it", "backup", db, "Dogwood", err='"Dogwood" failed the drive test')
    expect(2, "U114: backup --plugged names it and backs up Elm", "backup", db, "--plugged", err='"Dogwood" failed the drive test',
           no_err="this drive failed")
    j = json_out("need", db)
    if j and j.get("files_at_risk"):
        bad("U114: Elm should have been backed up: %r" % j)
    HW.clear()


# ---- U115: status does not count a stopped root's files as "not on it" ------------------------------
if want("U115"):
    db, base, r = roots("u115", "Docs", "Music")
    expect(0, "U115: scan", "scan", db)
    expect(0, "U115: stop Music", "root-stop", db, "Music")
    f = folder(base, "fig")
    expect(0, "U115: set up Fig", "drive", db, f, "Fig")
    expect(None, "U115: back up Fig", "backup", db, "Fig")
    j = json_out("status", db, "Fig")
    jj = j[0] if isinstance(j, list) and j else j
    if not jj or jj.get("files_not_here") != 0 or jj.get("files_stopped_roots") != 3:
        bad("U115: status --json of Fig: %r" % j)
    expect(None, "U115: status gives them a line of their own", "status", db, "Fig",
           out="in backup roots you stopped", no_out="not on it:     3 files")


# ---- U25: a file the scan cannot read is counted as never backed up, exit 2 ---------------------------
if want("U25"):
    db, base, r = roots("u25", "Docs")
    write(os.path.join(r["Docs"], "locked.lock"), "cannot be read " * 20)
    U = {"BRODALF_TEST_UNREADABLE": ".lock"}
    expect(0, "U25: goal of one copy", "target", db, "1")
    expect(None, "U25: scan", "scan", db, env=U)
    d = folder(base, "D")
    expect(0, "U25: set up D", "drive", db, d, "Dee")
    expect(2, "U25: backup says the file was never backed up", "backup", db, "Dee", env=U,
           out=["1 file is never backed up: the scan could not read it"])
    expect(2, "U25: backup --scan does not say it holds every file", "backup", db, "Dee", "--scan", env=U,
           no_out="holds every file", out="never backed up")
    expect(2, "U25: pending counts it", "pending", db, "Dee", out=["could not read", "Docs/locked.lock"])
    j = json_out("pending", db)
    if not j or j.get("files_unread") != 1:
        bad("U25: pending --json: %r" % j)
    expect(2, "U25: at-risk lists it", "at-risk", db, out="locked.lock")


# ---- U23: changed does not call a drive current when it holds only older versions -------------------
if want("U23"):
    db, base, r = roots("u23", "Docs")
    expect(0, "U23: scan", "scan", db)
    a, b = folder(base, "A"), folder(base, "B")
    expect(0, "U23: set up A", "drive", db, a, "Ash")
    expect(0, "U23: set up B", "drive", db, b, "Birch")
    expect(None, "U23: back up A", "backup", db, "Ash")
    expect(None, "U23: back up B", "backup", db, "Birch")
    write(os.path.join(r["Docs"], "f0.txt"), "changed since " * 30)
    expect(0, "U23: scan the change", "scan", db)
    expect(None, "U23: back up A only", "backup", db, "Ash")
    expect(None, "U23: changed B", "changed", db, "Birch", no_out="every file this drive holds is as it is now",
           out="only an older version of 1 file")


# ---- U21, U176: a place keeps free only room for BRODALF's own next files; no room is said ------------
if want("U176"):
    db, base, r = roots("u176", "Docs", files=21)
    expect(0, "U176: scan", "scan", db)
    expect(0, "U176: star Docs", "star", db, "Docs")
    pl = folder(base, "place")
    SPACE[pl] = 220 * MB
    expect(0, "U176: place with a 100 MB limit", "place", db, pl, "Shelf on the NAS", "--limit", "100MB")
    j = json_out("places", db)
    p0 = (j or [{}])[0] if isinstance(j, list) else (j or {})
    if p0.get("waiting_files") != 21 or p0.get("no_room_files"):
        bad("U176: places should have the 21 starred files waiting: %r" % j)
    expect(None, "U176: backup copies the starred files", "backup", db, "Shelf on the NAS", out="21 copied", no_any="Nothing fits")
    SPACE.clear()

if want("U21"):
    db, base, r = roots("u21", "Docs", files=5)
    expect(0, "U21: scan", "scan", db)
    expect(0, "U21: star Docs", "star", db, "Docs")
    pl = folder(base, "place")
    SPACE[pl] = 1 << 40
    expect(0, "U21: place", "place", db, pl, "Shelf on the NAS")
    SPACE[pl] = 1  # its disk is full
    j = json_out("places", db)
    p0 = (j or [{}])[0] if isinstance(j, list) else (j or {})
    if p0.get("waiting_files") != 0 or p0.get("no_room_files") != 5:
        bad("U21: places should promise nothing and say 5 have no room: %r" % j)
    expect(None, "U21: places says why", "places", db, out="no room:", no_out="go there at its next backup")
    expect(None, "U21: the backup copies nothing either", "backup", db, "Shelf on the NAS", no_out="5 copied")
    SPACE.clear()


# ---- U20: BRODALF's own database copy does not take a place past its limit ----------------------------
if want("U20"):
    db, base, r = roots("u20", "Docs", files=3)
    expect(0, "U20: scan", "scan", db)
    expect(0, "U20: star Docs", "star", db, "Docs")
    pl = folder(base, "place")
    expect(0, "U20: place", "place", db, pl, "Shelf on the NAS", "--limit", "10MB")
    expect(None, "U20: first backup", "backup", db, "Shelf on the NAS")
    j = json_out("places", db)
    p0 = (j or [{}])[0] if isinstance(j, list) else (j or {})
    used = p0.get("used_bytes", 0)
    held = [os.path.join(p, f) for p, _, fs in os.walk(pl) for f in fs if f.startswith("catalog-r")]
    lim = used + os.path.getsize(sorted(held)[-1]) // 2  # room for half a database copy more
    expect(0, "U20: limit just past what is used", "place-limit", db, "Shelf on the NAS", str(lim))
    expect(0, "U20: a change of the database alone", "option", db, "check_days", "41")
    expect(None, "U20: backup with nothing to copy", "backup", db, "Shelf on the NAS",
           any_="the database was not copied to the place")
    j = json_out("places", db)
    p0 = (j or [{}])[0] if isinstance(j, list) else (j or {})
    if p0.get("used_bytes", 0) > lim:
        bad("U20: the place uses %r of a %d limit" % (p0.get("used_bytes"), lim))


# ---- U65: place limits of 0, below what is used; a place inside a drive's BRODALF folder ----------
if want("U65"):
    db, base, r = roots("u65", "Docs", files=3)
    expect(0, "U65: scan", "scan", db)
    expect(0, "U65: star Docs", "star", db, "Docs")
    pl = folder(base, "place")
    expect(1, "U65: --limit 0 refused", "place", db, pl, "Shelf on the NAS", "--limit", "0", err="would let nothing go there")
    expect(0, "U65: place", "place", db, pl, "Shelf on the NAS")
    expect(1, "U65: place-limit 0 refused", "place-limit", db, "Shelf on the NAS", "0", err="would let nothing go there")
    expect(None, "U65: back up the place", "backup", db, "Shelf on the NAS")
    expect(0, "U65: a limit below what is used is said", "place-limit", db, "Shelf on the NAS", "1KB", any_="already uses")
    expect(0, "U65: none still means no limit", "place-limit", db, "Shelf on the NAS", "none", out="has no limit now")
    d = folder(base, "drive")
    expect(0, "U65: a drive", "drive", db, d, "Oak")
    inner = folder(os.path.join(d, "BRODALF"), "inner")
    expect(1, "U65: a place inside the drive's BRODALF folder is refused", "place", db, inner, "Folder on the Oak drive",
           err="cannot be a place")


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
