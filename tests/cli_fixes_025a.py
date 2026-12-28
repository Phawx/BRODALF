#!/usr/bin/env python3
"""Group a of the 0.25.0 critique fixes: which disk a drive or a backup root
is on. Each block names the critique finding (C3 is finding 3, W1 the
window-app finding W1, checked here on the command line).

C3  drive --wiped and --same refuse a disk that is not that drive, and an
    old drive ID file is never taken for the drive once it was set up again.
C4  two partitions of a disk with no serial number count once, also when
    never plugged in together (the disk's lasting ID: its partition table's).
W1  a drive on the same disk as the backup root, that disk with no serial
    number, does not count for that root's files.
W2  a drive on the same disk as a drive marked lost stays linked to it, and
    marking a drive lost names the drives on its disk.
C20 a wiped drive named by its name gets the --wiped advice, not "try again".

Run as  cli_fixes_025a.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [C3 W1 ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c: its
BRODALF_TEST_HW says what each folder's disk says about itself, and
BRODALF_TEST_SYSFS / BRODALF_TEST_SYSDEV make the real Linux disk reader read
a made-up /sys, /dev/disk/by-uuid and /run/udev/data.
"""
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
CLI_HW = os.path.abspath(sys.argv[2])
WORK = os.path.abspath(sys.argv[3])
ONLY = set(a.upper() for a in sys.argv[4:])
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
          "BRODALF_TEST_SYSFS", "BRODALF_TEST_SYSDEV"):
    ENV.pop(k, None)
ENV.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE,
           TMPDIR=os.path.join(WORK, "tmp"), HOME=os.path.join(WORK, "home"))
os.makedirs(ENV["TMPDIR"])
os.makedirs(ENV["HOME"])
HW = {}      # folder -> "model|serial|bytes|volume serial|disk now|disk id"
SYSDEV = {}  # folder -> "major:minor", read through the made-up sysfs


def run(*args, env=None, hw=False):
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in HW.items())
        e["BRODALF_TEST_SYSFS"] = os.path.join(WORK, "fakesys")
        e["BRODALF_TEST_SYSDEV"] = ";".join("%s=%s" % kv for kv in SYSDEV.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=False, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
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
    return rc, o, e


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def folder(*parts):
    p = os.path.join(WORK, *parts)
    os.makedirs(p, exist_ok=True)
    return p


def fresh(name, files=4, hw=False):
    base = folder(name)
    src = folder(name, "src")
    for i in range(files):
        write(os.path.join(src, "f%d.txt" % i), ("file %d of %s " % (i, name)) * 200)
    db = os.path.join(base, "c.brodalf")
    # The files' own disk, one of its own (else it is whatever disk the
    # work folder is on, which may be the drives' too).
    HW[src] = "ROOTDISK|ROOTSER-%s|1000000000000|ROOTVOL|disk:0@R|" % name
    expect(0, name + ": new", "new", db, src, hw=hw)
    expect(0, name + ": target", "target", db, "2", hw=hw)
    expect(0, name + ": scan", "scan", db, hw=hw)
    return db, base, src


def blank(*folders):
    """Disks that say nothing about themselves: no model, serial, size,
    volume serial or disk number (a stick in a card reader, read so)."""
    for f in folders:
        HW[f] = "|||||"


def id_file(drive):
    top = os.path.join(drive, "BRODALF")
    for d in os.listdir(top):
        p = os.path.join(top, d, "BRODALF.media")
        if os.path.exists(p):
            return p
    return None


def short(n, of):
    return "%d of %d files" % (n, of)


# ---- C3: --wiped and --same take only the drive's own disk ---------------------------------------
if want("C3"):
    # 1. No disk identity at all (plain brodalf-cli): DriveA's disk away,
    # a blank disk C set up as DriveA wiped. When the real DriveA comes
    # back, its old ID file is not taken for DriveA, and its copies are not
    # counted again.
    db, base, src = fresh("c3plain", hw=True)
    a, b, c = folder("c3plain", "mA"), folder("c3plain", "mB"), folder("c3plain", "mC")
    blank(a, b, c)
    expect(0, "C3 plain: DriveA", "drive", db, a, "DriveA", hw=True)
    expect(0, "C3 plain: DriveB", "drive", db, b, "DriveB", hw=True)
    expect(0, "C3 plain: backup", "backup", db, a, b, hw=True)
    os.rename(a, a + ".away")
    expect(0, "C3 plain: --wiped on another, blank disk (only its place differs: said)", "drive", db, c, "--wiped",
           "DriveA", "--yes", any_=["last seen at " + a], hw=True)
    os.rename(a + ".away", a)
    expect(None, "C3 plain: the old DriveA back, by its folder", "backup", db, a,
           any_="set up again", no_any=["there again as they were", "count again"], hw=True)
    expect(1, "C3 plain: the old DriveA's disk set up again", "drive", db, a, "DriveA", hw=True,
           err=["from before it was set up again", "nothing was changed"], no_any="nothing to do")
    expect(2, "C3 plain: need, old DriveA plugged in", "need", db, out=short(4, 4), hw=True)
    os.rename(a, a + ".away")
    rc, o, e = expect(None, "C3 plain: status DriveA (the blank disk)", "status", db, "DriveA", no_out="up to date:    4 files", hw=True)
    expect(2, "C3 plain: need, old DriveA away", "need", db, out=short(4, 4), hw=True)
    os.rename(a + ".away", a)
    expect(None, "C3 plain: --plugged leaves the old DriveA out", "backup", db, "--plugged",
           no_any=["there again as they were", "count again"], hw=True)
    # The blank disk took the copies as DriveA: two places again.
    expect(0, "C3 plain: need after --plugged", "need", db, out=short(0, 4), hw=True)

    # 2. --same DriveA on DriveB's disk (its ID file gone), no disk
    # identity: the database copies on the disk are DriveB's.
    db, base, src = fresh("c3same", hw=True)
    a, b = folder("c3same", "mA"), folder("c3same", "mB")
    blank(a, b)
    expect(0, "C3 same: DriveA", "drive", db, a, "DriveA", hw=True)
    expect(0, "C3 same: DriveB", "drive", db, b, "DriveB", hw=True)
    expect(0, "C3 same: backup A", "backup", db, a, hw=True)
    expect(0, "C3 same: backup B", "backup", db, b, hw=True)
    os.rename(a, a + ".away")
    os.remove(id_file(b))
    expect(1, "C3 same: --same DriveA on DriveB's disk", "drive", db, b, "--same", "DriveA", "--yes",
           err=['"DriveB"', "nothing was changed"], no_out="keep counting", hw=True)
    # DriveB's own name: taken, as before.
    expect(0, "C3 same: --same DriveB on its own disk", "drive", db, b, "--same", "DriveB", "--yes", out="keep counting", hw=True)
    os.rename(a + ".away", a)

    # 3. With disk identity (brodalf-cli-hw): a disk with another serial
    # number, or with none and another size, is refused for --wiped, the
    # difference named; the drive's own disk, wiped, is taken.
    db, base, src = fresh("c3hw", hw=True)
    a, b, c, d = (folder("c3hw", n) for n in ("mA", "mB", "mC", "mD"))
    HW[a] = "DiskA|SERIAL-AAAA|209715200|VOLA|disk1|"
    HW[b] = "DiskB|SERIAL-BBBB|209715200|VOLB|disk2|"
    HW[c] = "DiskC|SERIAL-CCCC|104857600|VOLC|disk3|"
    HW[d] = "|||VOLD|disk4|"
    expect(0, "C3 hw: DriveA", "drive", db, a, "DriveA", hw=True)
    expect(0, "C3 hw: DriveB", "drive", db, b, "DriveB", hw=True)
    expect(0, "C3 hw: backup", "backup", db, a, b, hw=True)
    os.rename(a, a + ".away")
    expect(1, "C3 hw: --wiped on a disk with another serial number", "drive", db, c, "--wiped", "DriveA", "--yes", hw=True,
           err=["SERIAL-CCCC", "SERIAL-AAAA", "nothing was changed"], no_out="set up")
    # DriveA's BRODALF folder copied to another disk, its ID file left out.
    shutil.copytree(os.path.join(a + ".away", "BRODALF"), os.path.join(c, "BRODALF"))
    os.remove(id_file(c))
    expect(1, "C3 hw: --same on a disk with another serial number", "drive", db, c, "--same", "DriveA", "--yes", hw=True,
           err=["SERIAL-CCCC", "nothing was changed"])
    os.rename(a + ".away", a)
    # The drive's own disk, wiped (its BRODALF folder gone): taken.
    shutil.rmtree(os.path.join(a, "BRODALF"))
    expect(0, "C3 hw: --wiped on DriveA's own disk", "drive", db, a, "--wiped", "DriveA", "--yes", hw=True,
           out="marked missing", no_any="last seen at")
    # A disk that says no serial number: told by its size.
    db, base, src = fresh("c3size", hw=True)
    e1, e2 = folder("c3size", "mE"), folder("c3size", "mF")
    HW[e1] = "Stick||8000000000|VOLE|disk5|"
    HW[e2] = "Stick||16000000000|VOLF|disk6|"
    expect(0, "C3 size: Stick", "drive", db, e1, "Stick", hw=True)
    expect(0, "C3 size: backup", "backup", db, e1, hw=True)
    os.rename(e1, e1 + ".away")
    expect(1, "C3 size: --wiped on a disk of another size", "drive", db, e2, "--wiped", "Stick", "--yes", hw=True,
           err=["nothing was changed", "16000000000 bytes", "8000000000 bytes"])
    os.rename(e1 + ".away", e1)

# ---- A made-up /sys, /dev/disk/by-uuid and /run/udev/data -----------------------------------------
FAKE = os.path.join(WORK, "fakesys")


def block(name, devno, parent=None, sectors=62500000, table=None):
    """A block device in the made-up sysfs: a disk with no model and no
    serial (no device folder), or a partition of one. table: the udev
    database's partition table ID of the disk, (type, uuid)."""
    rel = os.path.join("devices", "virtual", "block", *((parent, name) if parent else (name,)))
    d = os.path.join(FAKE, "sys", rel)
    os.makedirs(d, exist_ok=True)
    write(os.path.join(d, "dev"), devno + "\n")
    write(os.path.join(d, "size"), "%d\n" % sectors)
    if parent:
        write(os.path.join(d, "partition"), "1\n")
    links = os.path.join(FAKE, "sys", "dev", "block")
    os.makedirs(links, exist_ok=True)
    os.symlink(os.path.join("..", "..", rel), os.path.join(links, devno))
    if table:
        write(os.path.join(FAKE, "run", "udev", "data", "b" + devno),
              "S:disk/by-path/x\nE:ID_PART_TABLE_TYPE=%s\nE:ID_PART_TABLE_UUID=%s\nG:systemd\n" % table)
    return rel


def unplug_block(devno):
    """The disk's device number goes (as when it is unplugged): its link."""
    os.remove(os.path.join(FAKE, "sys", "dev", "block", devno))


# ---- C4: partitions of one disk with no serial number, never plugged in together --------------
if want("C4"):
    # The hook's disk ID: Q1 on disk:5, later Q2 alone on disk:7 (Windows
    # gave the disk another number), and on disk:5 again.
    for tag, n1, n2 in (("renumbered", "disk:5", "disk:7"), ("same number", "disk:5", "disk:5")):
        db, base, src = fresh("c4" + tag.replace(" ", ""), files=3, hw=True)
        q1, q2 = folder(base, "mQ1"), folder(base, "mQ2")
        HW[q1] = "|||VOLQ1|%s@Q1|mbr:1A2B3C4D/32017047552" % n1
        expect(0, "C4 %s: set up Q1" % tag, "drive", db, q1, "Q1", hw=True)
        expect(0, "C4 %s: back up to Q1" % tag, "backup", db, q1, hw=True)
        os.rename(q1, q1 + ".away")
        HW[q2] = "|||VOLQ2|%s@Q2|mbr:1A2B3C4D/32017047552" % n2
        expect(0, "C4 %s: set up Q2 alone" % tag, "drive", db, q2, "Q2", hw=True, any_='on the same disk as the drive "Q1"')
        expect(None, "C4 %s: back up to Q2" % tag, "backup", db, q2, hw=True)
        expect(2, "C4 %s: need counts one place" % tag, "need", db, hw=True, out=short(3, 3))
        expect(None, "C4 %s: drives says why" % tag, "drives", db, hw=True, out='on the same disk as the drive "Q1"')
        os.rename(q1 + ".away", q1)
        del HW[q1], HW[q2]

    # Through the real Linux reader: the partition table's ID in udev's
    # database, read for the partition's whole disk.
    block("loop20", "7:320", table=("gpt", "6f2b3c1e-0d4a-4c55-9a7e-1f0e2d3c4b5a"))
    block("loop20p1", "7:321", parent="loop20")
    block("loop20p2", "7:322", parent="loop20")
    db, base, src = fresh("c4sys", files=3, hw=True)
    p1, p2 = folder("c4sys", "duo1"), folder("c4sys", "duo2")
    SYSDEV[p1] = "7:321"
    expect(0, "C4 sysfs: set up Duo A", "drive", db, p1, "Duo A", hw=True)
    expect(0, "C4 sysfs: back up to Duo A", "backup", db, p1, hw=True)
    del SYSDEV[p1]
    os.rename(p1, p1 + ".away")
    SYSDEV[p2] = "7:322"
    expect(0, "C4 sysfs: set up Duo B alone", "drive", db, p2, "Duo B", hw=True, any_='on the same disk as the drive "Duo A"')
    expect(None, "C4 sysfs: back up to Duo B", "backup", db, p2, hw=True)
    expect(2, "C4 sysfs: need counts one place", "need", db, hw=True, out=short(3, 3))
    os.rename(p1 + ".away", p1)
    del SYSDEV[p2]

    # Two disks, two partition table IDs: two places, no warning.
    block("loop21", "7:336", table=("dos", "0badcafe"))
    block("loop21p1", "7:337", parent="loop21")
    db, base, src = fresh("c4two", files=3, hw=True)
    t1, t2 = folder("c4two", "one"), folder("c4two", "two")
    SYSDEV[t1], SYSDEV[t2] = "7:321", "7:337"
    expect(0, "C4 two: set up One", "drive", db, t1, "One", hw=True)
    expect(0, "C4 two: set up Two", "drive", db, t2, "Two", hw=True, no_any="same disk")
    expect(None, "C4 two: back up to both", "backup", db, t1, t2, hw=True)
    expect(0, "C4 two: need counts two places", "need", db, hw=True, out=short(0, 3), no_any="same disk")
    del SYSDEV[t1], SYSDEV[t2]

    # A disk that tells neither a serial number nor a disk ID: drives says
    # that another partition of it cannot be told apart from another disk.
    db, base, src = fresh("c4none", files=3, hw=True)
    n1 = folder("c4none", "stick")
    HW[n1] = "|||VOLN|disk:9@N|"
    expect(0, "C4 none: set up Stick", "drive", db, n1, "Stick", hw=True)
    expect(None, "C4 none: drives says the disk cannot be told", "drives", db, hw=True,
           out="cannot be told apart")
    # One that tells its disk ID: not said.
    db, base, src = fresh("c4some", files=3, hw=True)
    s1 = folder("c4some", "stick")
    HW[s1] = "|||VOLS|disk:9@S|gpt:0e1d2c3b-4a59-6877-8695-a4b3c2d1e0f9/64023257088"
    expect(0, "C4 some: set up Stick", "drive", db, s1, "Stick", hw=True)
    expect(None, "C4 some: drives", "drives", db, hw=True, no_out="cannot be told apart")

# ---- W1: the backup root and a drive on two partitions of one disk with no serial number ----------
if want("W1"):
    for tag, root_hw, drive_hw in (
            ("disk now", "NVME DISK||1000000000000|AAAA-0001|blk:259:0@259:1|",
             "NVME DISK||1000000000000|BBBB-0002|blk:259:0@259:2|"),
            ("disk id", "NVME DISK||1000000000000|AAAA-0001|blk:259:0@259:1|gpt:11111111-2222-3333-4444-555555555555/1000000000000",
             # Its device is not told: seen at one moment on two devices, the two are two disks (a sector copy).
             "NVME DISK||1000000000000|BBBB-0002||gpt:11111111-2222-3333-4444-555555555555/1000000000000")):
        name = "w1" + tag.replace(" ", "")
        base = folder(name)
        src = folder(name, "src")
        for i in range(6):
            write(os.path.join(src, "f%d.bin" % i), "x" * (1500 * (i + 1)))
        a, o = folder(name, "dA"), folder(name, "dC")
        HW[src] = root_hw
        HW[a] = drive_hw
        HW[o] = "OTHERDSK|OTHSER77|500000000000|DDDD-0003|blk:8:32@8:33|"
        db = os.path.join(base, "t.brodalf")
        expect(0, "W1 %s: new" % tag, "new", db, src, hw=True)
        expect(0, "W1 %s: target" % tag, "target", db, "2", hw=True)
        expect(0, "W1 %s: scan" % tag, "scan", db, hw=True)
        expect(0, "W1 %s: SamePart" % tag, "drive", db, a, "SamePart", hw=True)
        expect(0, "W1 %s: Other" % tag, "drive", db, o, "Other", hw=True)
        expect(None, "W1 %s: backup" % tag, "backup", db, "SamePart", "Other", hw=True)
        expect(None, "W1 %s: drives" % tag, "drives", db, hw=True, out="on the same disk as your files")
        expect(2, "W1 %s: at-risk" % tag, "at-risk", db, hw=True, out="6 of 6 files are short")
        expect(None, "W1 %s: drive-test refused" % tag, "drive-test", db, "SamePart", "write", "--yes", hw=True,
               any_="same disk as your files")
        for p in (src, a, o):
            del HW[p]

# ---- W2: a drive marked lost keeps its link to the drives on its disk -----------------------------
if want("W2"):
    db, base, src = fresh("w2", files=4, hw=True)
    pa, pb, oc = folder("w2", "dA"), folder("w2", "dB"), folder("w2", "dC")
    HW[pa] = "USB DISK|USBSER01|64000000000|AAAA-0001|disk:3@A|"
    HW[pb] = "USB DISK|USBSER01|64000000000|BBBB-0002|disk:3@B|"
    HW[oc] = "OTHERDSK|OTHSER77|500000000000|CCCC-0003|disk:4@C|"
    expect(0, "W2: PartA", "drive", db, pa, "PartA", hw=True)
    expect(0, "W2: PartB", "drive", db, pb, "PartB", hw=True)
    expect(0, "W2: Other", "drive", db, oc, "Other", hw=True)
    expect(None, "W2: backup", "backup", db, pa, pb, oc, hw=True)
    expect(0, "W2: two places", "need", db, hw=True, out=short(0, 4))
    # The question names the drive on the same disk and what marking means.
    expect(1, "W2: drive-lost asks, naming PartB", "drive-lost", db, "PartA", "lost", hw=True,
           err=['"PartB"', "same disk"])
    expect(0, "W2: drive-lost PartA", "drive-lost", db, "PartA", "lost", "--yes", hw=True,
           out=['"PartB"', 'drive-lost', 'PartB lost'])
    # The link stays: PartB is told to be on PartA's disk, marked lost.
    expect(None, "W2: drives", "drives", db, hw=True, out=['on the same disk as the drive "PartA"', "marked as lost"])
    expect(None, "W2: need warns of PartB", "need", db, hw=True, any_=['"PartB"', '"PartA"', "marked as lost"])
    # Marking PartB too: it no longer stands in.
    expect(0, "W2: drive-lost PartB", "drive-lost", db, "PartB", "lost", "--yes", hw=True)
    expect(2, "W2: need after both", "need", db, hw=True, out=short(4, 4))
    for p in (pa, pb, oc):
        del HW[p]

# ---- C20: a wiped drive named by its name ---------------------------------------------------------
if want("C20"):
    db, base, src = fresh("c20", hw=True)
    a, b = folder("c20", "mA"), folder("c20", "mB")
    blank(a, b)
    expect(0, "C20: DriveA", "drive", db, a, "DriveA", hw=True)
    expect(0, "C20: DriveB", "drive", db, b, "DriveB", hw=True)
    expect(0, "C20: backup", "backup", db, a, b, hw=True)
    shutil.rmtree(os.path.join(b, "BRODALF"))
    write(os.path.join(b, "new file on the wiped disk.txt"), "hello\n")
    for cmd in (["backup", db, "DriveB"], ["check", db, "DriveB"]):
        rc, o, e = expect(1, "C20: %s by name" % cmd[0], *cmd, any_=["--wiped", "DriveB"],
                          no_any="where it was last seen (", hw=True)
    # By its folder: as before.
    expect(1, "C20: backup by folder", "backup", db, b, any_="--wiped", hw=True)


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
