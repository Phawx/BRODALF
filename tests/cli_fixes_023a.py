#!/usr/bin/env python3
"""Family A of the 0.23.0 full pass (drive identity and setup), the command
line's side: each block names the finding (Uxx) it checks.

Run as  cli_fixes_023a.py <brodalf-cli> <brodalf-cli-hw> <empty work folder>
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
    expect(0, name + ": scan", "scan", db, hw=True)  # the disks of this PC are not the ones made up later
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


# ---- U104: two partitions of one disk that says no serial number ---------------------------------
if want("U104"):
    db, base = fresh("u104")
    p1, p2 = folder(base, "duo1"), folder(base, "duo2")
    HW[p1] = ("", "", 64000000000, "1111-AAAA", "blk:7:16")
    HW[p2] = ("", "", 64000000000, "2222-BBBB", "blk:7:16")
    expect(0, "U104: set up Duo A", "drive", db, p1, "Duo A", hw=True)
    expect(0, "U104: set up Duo B on the same disk", "drive", db, p2, "Duo B", hw=True,
           any_='is on the same disk as the drive "Duo A"')
    expect(None, "U104: back up to both", "backup", db, p1, p2, hw=True)
    expect(None, "U104: need counts one place", "need", db, hw=True, no_out="0 of 3 files")
    del HW[p1], HW[p2]

# ---- U223: a sector clone set up as a new drive is another disk ------------------------------
if want("U223"):
    db, base = fresh("u223")
    k, c = folder(base, "kestrel"), folder(base, "clone")
    HW[k] = ("", "", 32000000000, "AAAA-1111", "blk:7:0")
    HW[c] = ("", "", 32000000000, "AAAA-1111", "blk:7:32")
    expect(0, "U223: set up Kestrel", "drive", db, k, "Kestrel", hw=True)
    expect(None, "U223: back up to Kestrel", "backup", db, k, hw=True)
    expect(0, "U223: set up the clone, both plugged in", "drive", db, c, "Swift", hw=True,
           no_any=["same disk", "volume serial"])
    expect(None, "U223: back up to Swift", "backup", db, c, hw=True)
    expect(None, "U223: two places", "need", db, hw=True, no_any=["same disk", "volume serial"],
           out="0 of 3 files")
    # Never seen together: said as a shared volume serial, not as one disk.
    k2 = folder(base, "kestrel2")
    HW[k2] = ("", "", 16000000000, "CCCC-2222", "blk:7:48")
    expect(0, "U223: set up Kite", "drive", db, k2, "Kite", hw=True)
    os.rename(k2, k2 + ".away")
    c2 = folder(base, "clone2")
    HW[c2] = ("", "", 16000000000, "CCCC-2222", "blk:7:64")
    expect(0, "U223: set up Kite's clone, Kite away", "drive", db, c2, "Hawk", hw=True,
           any_='shares a volume serial number with the drive "Kite"', no_any="is on the same disk as the drive")
    for p in (k, c, k2, c2):
        HW.pop(p, None)

# ---- U153: a dd clone or a copied BRODALF folder on a disk with no serial ---------------------
if want("U153"):
    db, base = fresh("u153")
    k, big = folder(base, "kestrel"), folder(base, "bigger")
    HW[k] = ("", "", 8000000000, "DDDD-0001", "blk:7:80")
    expect(0, "U153: set up Kestrel", "drive", db, k, "Kestrel", hw=True)
    expect(None, "U153: back up to Kestrel", "backup", db, k, hw=True)
    # dd to a bigger disk (same volume serial), the original put away.
    shutil.copytree(os.path.join(k, "BRODALF"), os.path.join(big, "BRODALF"))
    os.rename(k, k + ".away")
    HW[big] = ("", "", 16000000000, "DDDD-0001", "blk:7:96")
    write(os.path.join(base, "src", "new.txt"), "a new file " * 100)
    expect(0, "U153: scan the new file", "scan", db)
    expect(None, "U153: backup to the clone is told", "backup", db, big, hw=True,
           any_=["is on a different disk than before", "check"])
    expect(None, "U153: the clone's copies do not count", "drives", db, hw=True, any_="Kestrel")
    o, _ = expect(None, "U153: status", "status", db, "Kestrel", hw=True)
    # The original back: no copy made on the clone counts for it.
    shutil.rmtree(big)
    os.rename(k + ".away", k)
    expect(None, "U153: the original back is told too", "backup", db, k, hw=True,
           any_="is on a different disk than before")
    expect(None, "U153: the new file is short", "need", db, hw=True, out="have fewer than")
    for p in (k, big):
        HW.pop(p, None)

# ---- U01, U02: --wiped and --same refused while the drive is plugged in elsewhere -------------
if want("U01") or want("U02"):
    db, base = fresh("u01")
    blue, red, wipe = folder(base, "blue"), folder(base, "red"), folder(base, "wipe")
    disks(os.path.join(base, "src"), blue, red, wipe)
    expect(0, "U01: set up Blue", "drive", db, blue, "Blue WD")
    expect(0, "U01: set up Red", "drive", db, red, "Red Vault")
    expect(0, "U01: back up", "backup", db, blue, red)
    expect(1, "U01: taken name, no --wiped hint", "drive", db, wipe, "Blue WD",
           err=["plugged in at", blue], no_err="--wiped")
    expect((1, 2), "U01: --wiped refused", "drive", db, wipe, "--wiped", "Blue WD", "--yes",
           any_=["plugged in at", blue], no_any="marked missing")
    if os.path.exists(os.path.join(wipe, "BRODALF")):
        bad("U01: a drive ID file was written in the wiped folder")
    expect(0, "U01: Blue's copies still count", "need", db, out="0 of 3 files")
    # U02: Red's ID file gone, --same "Blue WD" on it while Blue is plugged in.
    rid = id_file(base, red)
    os.remove(rid)
    expect((1, 2), "U02: --same refused", "drive", db, red, "--same", "Blue WD", "--yes",
           any_=["plugged in at", blue])
    if os.path.exists(rid):
        bad("U02: an ID file was written on Red's disk")
    expect(0, "U02: --same as the drive it was", "drive", db, red, "--same", "Red Vault", "--yes")
    HW.clear()

# ---- U09: a drive wiped and plugged in again at its last folder is asked about -----------------
if want("U09"):
    db, base = fresh("u09")
    x = folder(base, "x")
    expect(0, "U09: set up Xen", "drive", db, x, "Xen")
    expect(0, "U09: back up", "backup", db, x)
    shutil.rmtree(os.path.join(x, "BRODALF"))
    expect((1, 2), "U09: a new name on the wiped disk asks", "drive", db, x, "Neo",
           any_=['"Xen"', "--wiped NAME", "--new"])
    o, _ = expect(0, "U09: nothing set up", "drives", db, no_out="Neo")
    # With another drive set up at its last folder and plugged in: not asked about.
    y = folder(base, "y")
    expect(0, "U09: --wiped", "drive", db, x, "--wiped", "Xen", "--yes")
    expect(0, "U09: set up Yod", "drive", db, y, "Yod")
    z = folder(base, "z")
    # Xen may still be named where the disk can be read and Zed turns out
    # to be on its disk (a same-disk warning), but never offered.
    o, e = expect(0, "U09: a plugged-in drive is not offered", "drive", db, z, "Zed", no_any=["--wiped", "--new", "Yod"])
    for line in (o + e).splitlines():
        if "Xen" in line and "same disk" not in line:
            bad("U09: a plugged-in drive is not offered: output has 'Xen': " + line)
    # A stick with no serial number, reformatted (a new volume serial) and
    # plugged in again at its last folder within the hour: asked about too.
    st = folder(base, "stick")
    disks(os.path.join(base, "src"))
    HW[st] = ("", "", 32000000000, "1A2B-3C4D", "blk:8:300")
    expect(0, "U09: set up Stick", "drive", db, st, "Stick")
    expect(0, "U09: back up to Stick", "backup", db, st)
    shutil.rmtree(os.path.join(st, "BRODALF"))
    HW[st] = ("", "", 32000000000, "5E6F-7A8B", "blk:8:300")
    expect((1, 2), "U09: the reformatted stick asks", "drive", db, st, "Other", any_=['"Stick"', "--wiped NAME", "--new"])
    expect(0, "U09: no Other", "drives", db, no_out="Other")
    HW.clear()

# ---- U16, U49, U122: after --wiped, the copies and database copies that went with it ----------
if want("U16") or want("U49") or want("U122"):
    db, base = fresh("u16")
    s = folder(base, "stick")
    expect(0, "U16: set up Stick", "drive", db, s, "Stick")
    expect(0, "U16: back up", "backup", db, s)
    expect(None, "U16: a database copy", "status", db, out="database copy: revision")
    shutil.rmtree(os.path.join(s, "BRODALF"))
    expect(0, "U16: --wiped", "drive", db, s, "--wiped", "Stick", "--yes", out="marked missing")
    expect(None, "U16: status knows no database copy", "status", db, out="database copy: none known",
           no_out="database copy: revision")
    expect(None, "U49: drives counts no copies", "drives", db, no_out=["copies: 3", "2 copies of the database",
                                                                       "1 copy of the database"])
    expect(0, "U122: check has nothing missing", "check", db, "Stick", no_any="missing on drive")
    expect(None, "U122: status has no problems", "status", db, no_out="missing or damaged")

# ---- U17: --encrypt or --hide-names on a known plain drive ----------------------------------------
if want("U17"):
    db, base = fresh("u17")
    p = folder(base, "plain")
    expect(0, "U17: set up Plain", "drive", db, p, "Plain")
    expect(1, "U17: --encrypt on it", "drive", db, p, "Plain", "--encrypt", any_="not encrypted",
           no_any="nothing to do")
    expect(0, "U17: without it", "drive", db, p, "Plain", out="nothing to do")

# ---- U161: the database's folder on a drive renamed ----------------------------------------
if want("U161"):
    db, base = fresh("u161")
    k = folder(base, "kestrel")
    expect(0, "U161: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U161: back up", "backup", db, k)
    top = os.path.join(k, "BRODALF")
    d = [n for n in os.listdir(top) if os.path.isdir(os.path.join(top, n))][0]
    os.rename(os.path.join(top, d), os.path.join(top, d + ".old"))
    expect(1, "U161: named, no --wiped", "drive", db, k, "Kestrel", any_=[d + ".old", "Rename it back"],
           no_any="--wiped")
    os.rename(os.path.join(top, d + ".old"), os.path.join(top, d))
    expect(0, "U161: renamed back", "drive", db, k, "Kestrel", out="nothing to do")

# ---- U201: the lost-ID hint offers no --new; --new on a folder with the copies is refused ----------
if want("U201"):
    db, base = fresh("u201")
    k = folder(base, "kestrel")
    disks(os.path.join(base, "src"))
    HW[k] = ("", "", 64000000000, "", "")  # nothing read of its disk
    expect(0, "U201: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U201: back up", "backup", db, k)
    os.remove(id_file(base, k))
    expect(None, "U201: the hint", "drive", db, k, "Kite", any_="--same NAME", no_any="--new")
    expect((1, 2), "U201: --new refused", "drive", db, k, "Kite", "--new", any_="--same NAME")
    expect(0, "U201: no Kite", "drives", db, no_out="Kite")
    expect(None, "U201: need counts one place", "need", db, out="3 of 3 files")
    HW.clear()

# ---- U224: a drive inside another drive's BRODALF folder ----------------------------------------
if want("U224"):
    db, base = fresh("u224")
    k = folder(base, "kestrel")
    expect(0, "U224: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U224: back up", "backup", db, k)
    top = os.path.join(k, "BRODALF")
    d = [n for n in os.listdir(top) if os.path.isdir(os.path.join(top, n))][0]
    inner = folder(os.path.join(top, d), "x")
    expect(1, "U224: refused", "drive", db, inner, "Inner")
    if os.path.exists(os.path.join(inner, "BRODALF")):
        bad("U224: a drive was written inside Kestrel's folder")
    expect(0, "U224: no Inner", "drives", db, no_out="Inner")

# ---- U12: roots on a drive, drives in roots, a database on a drive ---------------------------
if want("U12"):
    db, base = fresh("u12")
    k = folder(base, "kestrel")
    expect(0, "U12: set up Kestrel", "drive", db, k, "Kestrel")
    expect(1, "U12: add the drive folder", "add", db, k)
    expect(1, "U12: add a folder holding the drive", "add", db, base)
    inner = folder(os.path.join(base, "src"), "inner")
    expect(1, "U12: --wiped inside a root", "drive", db, inner, "--wiped", "Kestrel", "--yes")
    if os.path.exists(os.path.join(inner, "BRODALF")):
        bad("U12: a drive was set up inside a root")
    expect(0, "U12: roots unchanged", "roots", db, no_out=[k, base + "\n"])
    expect(None, "U12: new on a drive warns", "new", os.path.join(k, "x.brodalf"), os.path.join(base, "src"),
           any_="backup drive")

# ---- U225: --wiped on a disk that still holds its copies; copies back said once -------------------
if want("U225"):
    db, base = fresh("u225", files=5)
    k = folder(base, "kestrel")
    disks(os.path.join(base, "src"), k)
    expect(0, "U225: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U225: back up", "backup", db, k)
    os.remove(id_file(base, k))
    expect(None, "U225: the hint is --same only", "drive", db, k, "Kestrel", any_="--same", no_any="--wiped")
    expect((1, 2), "U225: --wiped refused", "drive", db, k, "--wiped", "Kestrel", "--yes",
           any_=["still holds copies of", "5 of the 5"], no_any="marked missing")
    expect(0, "U225: still five copies", "pending", db, "Kestrel", no_out="f0.txt")
    expect(0, "U225: --same", "drive", db, k, "--same", "Kestrel", "--yes")
    # Copies marked missing and back again: said once, with a count.
    held = os.path.join(id_file(base, k).rsplit(os.sep, 1)[0], "src")
    aside = folder(base, "aside")
    for i in range(4):
        os.rename(os.path.join(held, "f%d.txt" % i), os.path.join(aside, "f%d.txt" % i))
    expect(None, "U225: check finds four missing", "check", db, "Kestrel", any_="4 missing")
    for i in range(4):
        os.rename(os.path.join(aside, "f%d.txt" % i), os.path.join(held, "f%d.txt" % i))
    o, e = expect(0, "U225: back again, said once", "backup", db, "Kestrel",
                  any_="4 copies marked missing are there again", no_any="the copy is there again")
    HW.clear()

# ---- U13: drive-found on a drive that failed its drive test --------------------------------------
if want("U13"):
    db, base = fresh("u13")
    s = folder(base, "stick")
    disks(os.path.join(base, "src"), s)
    T = {"BRODALF_TEST_FREE": "262144"}
    expect(0, "U13: set up Stick", "drive", db, s, "Stick")
    expect(0, "U13: test write", "drive-test", db, "Stick", "write", "--yes", env=T)
    tdir = [os.path.join(s, "BRODALF", n) for n in os.listdir(os.path.join(s, "BRODALF")) if n.endswith("-drive-test")][0]
    tf = sorted(os.listdir(tdir))[0]
    with open(os.path.join(tdir, tf), "r+b") as f:
        f.write(b"\0" * 4096)
    expect(None, "U13: test read fails", "drive-test", db, "Stick", "read", env=T)
    expect(0, "U13: lost", "drive-lost", db, "Stick", "lost", "--yes")
    expect(0, "U13: found", "drive-found", db, "Stick", out=["drive test", "drive-test"],
           no_out=["counts again", "check every copy"])
    HW.clear()

# ---- U14: no drive test on the files' disk ---------------------------------------------------------
if want("U14"):
    db, base = fresh("u14")
    d = folder(base, "here")
    expect(0, "U14: a drive on the files' disk is offered no test", "drive", db, d, "Here", no_any="drive-test")
    # Run with the hooked build and a small free space, so that a regression
    # writes 256 KB, not the test machine's whole free space.
    expect(1, "U14: drive-test write refused there", "drive-test", db, "Here", "write", "--yes",
           any_=["same disk as your files", "--anyway"], hw=True, env={"BRODALF_TEST_FREE": "262144"})
    if any(n.endswith("-drive-test") for n in os.listdir(os.path.join(d, "BRODALF"))):
        bad("U14: test data was written on the files' disk")
    # A drive on a disk of its own with room is offered one; with no room past the reserve, none.
    s = folder(base, "stick")
    disks(os.path.join(base, "src"), s)
    expect(0, "U14: a stick with room is offered a test", "drive", db, s, "Stick", env={"BRODALF_TEST_FREE": "262144"},
           out="drive-test")
    t = folder(base, "tiny")
    disks(t)
    expect(0, "U14: a stick with no room past the reserve is offered none", "drive", db, t, "Tiny",
           env={"BRODALF_TEST_FREE": "0"}, no_any="drive-test")
    HW.clear()

# ---- U159, U177: an ID file naming another database, or a folder or link in its place --------------
if want("U159") or want("U177"):
    for case in ("catalog", "folder", "link"):
        db, base = fresh("u159-" + case)
        k, o = folder(base, "kestrel"), folder(base, "osprey")
        disks(os.path.join(base, "src"), k, o)
        expect(0, case + ": set up Kestrel", "drive", db, k, "Kestrel")
        expect(0, case + ": set up Osprey", "drive", db, o, "Osprey")
        expect(0, case + ": back up", "backup", db, k, o)
        idf = id_file(base, k)
        if case == "catalog":
            text = open(idf).read()
            import re
            text = re.sub(r"catalog_uuid=.*", "catalog_uuid=00000000-1111-4222-8333-444444444444", text)
            os.remove(idf)
            write(idf, text)
        elif case == "folder":
            os.remove(idf)
            os.makedirs(idf)
        else:
            os.remove(idf)
            os.symlink(id_file(base, o), idf)
        o1, e1 = expect((1, 2, 4), case + ": backup to the folder", "backup", db, k, no_any=["not plugged in", "different"])
        o2, e2 = expect((1, 2, 4), case + ": backup by name", "backup", db, "Kestrel",
                        any_=["--same", k], no_any=["not plugged in where it was last seen", "different"])
        expect(1, case + ": drive gives the same answer", "drive", db, k, "Kestrel", any_="--same",
               no_any=["nothing to do", "already is the drive"])
        expect(0, case + ": --same puts it right", "drive", db, k, "--same", "Kestrel", "--yes")
        expect(0, case + ": backup works again", "backup", db, "Kestrel")
        if not os.path.exists(idf + ".damaged") and not os.path.lexists(idf + ".damaged"):
            bad(case + ": what was in the way was not kept as BRODALF.media.damaged")
        HW.clear()

# ---- U47: backup NAME with a damaged ID at its last place ---------------------------------------
if want("U47"):
    db, base = fresh("u47")
    r = folder(base, "red")
    disks(os.path.join(base, "src"), r)
    expect(0, "U47: set up Red", "drive", db, r, "Red Vault")
    expect(0, "U47: back up", "backup", db, r)
    write(id_file(base, r), "brodalf_media=1\nmedia_uuid=1f0c")
    expect(1, "U47: backup by name", "backup", db, "Red Vault", any_=["damaged", 'drive %s %s --same "Red Vault"' % (db, r)],
           no_any=["not plugged in", "<drive folder>"])
    expect(1, "U47: backup by folder", "backup", db, r, any_=["damaged", "--same"], no_any=["not plugged in", "<drive folder>"])
    HW.clear()

# ---- U158: backup --plugged with a plugged-in drive whose ID is gone ------------------------------
if want("U158"):
    db, base = fresh("u158")
    k, o = folder(base, "kestrel"), folder(base, "osprey")
    disks(os.path.join(base, "src"), k, o)
    expect(0, "U158: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U158: set up Osprey", "drive", db, o, "Osprey")
    expect(0, "U158: back up", "backup", db, k, o)
    os.remove(id_file(base, k))
    write(os.path.join(base, "src", "new.txt"), "new " * 100)
    expect(0, "U158: scan", "scan", db)
    expect(2, "U158: --plugged names it", "backup", db, "--plugged",
           any_=[k, "--same"])
    HW.clear()

# ---- U105: a drive at another folder than where it was last seen ----------------------------------
if want("U105"):
    db, base = fresh("u105")
    m = folder(base, "mid")
    disks(os.path.join(base, "src"), m)
    expect(0, "U105: set up Mid", "drive", db, m, "Mid")
    expect(0, "U105: back up", "backup", db, m)
    m2 = os.path.join(base, "mid-now")
    os.rename(m, m2)
    HW[m2] = HW.pop(m)
    write(os.path.join(base, "src", "new.txt"), "new " * 100)
    expect(0, "U105: scan", "scan", db)
    expect(0, "U105: backup by name finds it", "backup", db, "Mid", env={"BRODALF_TEST_MOUNTS": base},
           any_=["Mid", m2], no_any="not plugged in")
    expect(0, "U105: and knows where it is now", "drives", db, out=m2)
    HW.clear()

# ---- U211: one drive folder reached by two paths is one place ----------------------------------------
if want("U211"):
    db, base = fresh("u211")
    k = folder(base, "kestrel")
    disks(os.path.join(base, "src"), k)
    expect(0, "U211: set up Kestrel", "drive", db, k, "Kestrel")
    klink = os.path.join(base, "klink")
    os.symlink(k, klink)
    HW[klink] = HW[k]
    expect(0, "U211: backup by the folder and a link to it", "backup", db, k, klink,
           no_any=["at once", "copy of the other", "do not count"])
    expect(None, "U211: the copies count", "drives", db, no_any=["do not count", "at once"], out="copies:    3")
    expect(0, "U211: backup by the link alone", "backup", db, klink, no_any=["at once", "do not count"])
    HW.clear()

# ---- U178: the clone note names both folders --------------------------------------------------------
if want("U178"):
    db, base = fresh("u178")
    k, cp = folder(base, "kestrel"), os.path.join(base, "copied")
    disks(os.path.join(base, "src"), k)
    HW[cp] = ("Test disk", "SN999", 500000000000, "VS-0999", "blk:8:999")
    expect(0, "U178: set up Kestrel", "drive", db, k, "Kestrel")
    expect(0, "U178: back up", "backup", db, k)
    shutil.copytree(k, cp)
    o, e = expect(None, "U178: both given", "backup", db, k, cp, any_=["two places at once", k, cp])
    o, e = expect(None, "U178: check of the first alone names both", "check", db, k, any_=[k, cp])
    HW.clear()

# ---- U103, U157: a drive setup cut short after its ID file was written -----------------------------------
if want("U103") or want("U157"):
    db, base = fresh("u103")
    h, h2, g = folder(base, "heron"), folder(base, "heron2"), folder(base, "grebe")
    disks(os.path.join(base, "src"), h, h2, g)
    def cut_short(drive, name):
        """drive set up as name, cut short right after its ID file was
        written: the database as before, the drive holding only that file."""
        shutil.copy(db, db + ".before")
        expect(0, "set up " + name, "drive", db, drive, name)
        idf = id_file(base, drive)
        text = open(idf).read()
        shutil.rmtree(os.path.join(drive, "BRODALF"))
        write(idf, text)
        os.replace(db + ".before", db)

    cut_short(h, "Heron")
    expect(0, "U103: drive finishes it", "drive", db, h, "Heron", out=["Heron", "cut short"], env={"BRODALF_TEST_FREE": "262144"})
    expect(0, "U103: with the drive-test hint", "drive", db, h, "Heron", out="nothing to do")
    expect(0, "U103: Heron is a drive", "drives", db, out="Heron")
    # U157: the same cut, then the name given to another disk: the first one, plugged in, is named apart.
    cut_short(g, "Grebe")
    expect(0, "U157: another disk takes the name", "drive", db, h2, "Grebe")
    expect(0, "U157: back up to the first", "backup", db, g, any_='as "Grebe (2)"')
    o, _ = expect(0, "U157: two names", "drives", db, out=["Grebe (2)"])
    expect(0, "U157: Grebe by name still works", "backup", db, "Grebe")
    # A drive ID whose UUID differs only in letter case is the same drive.
    idf = id_file(base, h)
    text = open(idf).read()
    import re
    text = re.sub(r"media_uuid=(.*)", lambda m: "media_uuid=" + m.group(1).upper(), text)
    os.remove(idf)
    write(idf, text)
    expect(0, "U157: an upper-case UUID is the same drive", "backup", db, h, no_any=["re-registered", "same disk"])
    HW.clear()

# ---- U51: names and skip rules typed in either Unicode form (NFC, NFD) ---------------------------------------
if want("U51"):
    import unicodedata
    db, base = fresh("u51")
    a, b = folder(base, "a"), folder(base, "b")
    disks(os.path.join(base, "src"), a, b)
    nfc, nfd = unicodedata.normalize("NFC", "Clé USB"), unicodedata.normalize("NFD", "Clé USB")
    expect(0, "U51: set up an NFC name", "drive", db, a, nfc)
    expect(1, "U51: the same name in NFD is taken", "drive", db, b, nfd, any_="already called")
    expect(0, "U51: the NFD name finds the NFC drive", "backup", db, nfd)
    # A rule typed in NFC leaves out a file named in NFD, and the other way round.
    src = os.path.join(base, "src")
    write(os.path.join(src, unicodedata.normalize("NFD", "Résumé 2026.txt")), "cv " * 50)
    write(os.path.join(src, unicodedata.normalize("NFC", "Été.txt")), "summer " * 50)
    expect(0, "U51: NFC rule", "skip", db, "--add", unicodedata.normalize("NFC", "Résumé*"),
           no_any="marked deleted", any_="no longer backed up")
    expect(0, "U51: NFD rule", "skip", db, "--add", unicodedata.normalize("NFD", "Été*"))
    o, e = expect(0, "U51: scan", "scan", db)
    if "2 skipped" not in o + e:
        bad("U51: both files left out by their rules\n" + o + e)
    expect(1, "U51: --add with --reset refused", "skip", db, "--add", "x", "--reset", any_="one of")
    expect(0, "U51: --reset alone", "skip", db, "--reset", no_any="marked deleted")
    HW.clear()

# ---- (new blocks above this line) ----
if failures:
    print("%d check(s) failed" % len(failures))
    sys.exit(1)
print("all checks passed")
