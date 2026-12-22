#!/usr/bin/env python3
"""Group h2 of the 0.24.0 fix check: a database on a dropped line with only
an encrypted drive plugged in (U99), and two partitions or clones of a disk
that says no model and no serial (U104, U223). Each block names the finding.

Run as  cli_fixes_024h2.py <brodalf-cli> <brodalf-cli-hw> <empty work folder> [Uxx ...]
(POSIX only). brodalf-cli-hw is brodalf-cli with tests/hw_hook.c; here its
BRODALF_TEST_SYSFS and BRODALF_TEST_SYSDEV make the real Linux disk reader
(src/drive_hw.c) read a made-up /sys and /dev/disk/by-uuid, so a folder can
be a partition of a loop disk with no model, serial or volume serial.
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
PASS = "a good passphrase"
P = {"BRODALF_PASSPHRASE": PASS}
SYSDEV = {}  # folder -> "major:minor" of the block device it is on, read through the made-up sysfs


def run(*args, env=None, hw=False):
    e = dict(ENV)
    if hw:
        e["BRODALF_TEST_SYSFS"] = os.path.join(WORK, "fakesys")
        e["BRODALF_TEST_SYSDEV"] = ";".join("%s=%s" % kv for kv in SYSDEV.items())
    if env:
        e.update(env)
    p = subprocess.run([CLI_HW if hw else CLI] + list(args), cwd=WORK, env=e, stdin=subprocess.DEVNULL,
                       capture_output=True, text=True, timeout=180)
    return p.returncode, p.stdout, p.stderr


def expect(code, what, *args, env=None, hw=False, out=None, err=None, no_out=None, no_err=None, any_=None, no_any=None):
    rc, o, e = run(*args, env=env, hw=hw)
    if code is not None and rc != code:
        bad("%s: exit %d, expected %d\n%s%s" % (what, rc, code, o, e))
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


def folder(*parts):
    p = os.path.join(WORK, *parts)
    os.makedirs(p, exist_ok=True)
    return p


def copies_on(drive):
    top = os.path.join(drive, "BRODALF")
    names = []
    for d in os.listdir(top):
        if os.path.isdir(os.path.join(top, d)):
            names += [n for n in os.listdir(os.path.join(top, d)) if n.startswith("catalog-r")]
    return sorted(names)


# ---- U99: a database on the dropped line, an encrypted drive alone ------------------------------
# Two lines of one database: the file copied aside (line B) is backed up
# to an encrypted drive, Vault; the one kept (line A) saves past it. With
# only Vault plugged in, line A is told Vault's copy is another line's in
# every command that tells it for a plain drive. b_first: line B's copy was
# written before line A's own save of that revision (told without the
# passphrase); else after it (told once the passphrase is given).
def u99_case(tag, enc_args, b_first, more_drives=()):
    base = folder("u99" + tag)
    src = folder("u99" + tag, "R")
    for i in range(4):
        write(os.path.join(src, "ch%02d.txt" % i), "chapter %d\n" % i * 30)
    db = os.path.join(base, "a.brodalf")
    expect(0, "U99%s: new" % tag, "new", db, src)
    expect(0, "U99%s: passphrase" % tag, "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "U99%s: scan" % tag, "scan", db)
    amber, vault = folder("u99" + tag, "Amber"), folder("u99" + tag, "Vault")
    expect(0, "U99%s: Amber" % tag, "drive", db, amber, "Amber")
    expect(0, "U99%s: Vault" % tag, "drive", db, vault, "Vault", *enc_args, env=P)
    others = []
    for name in more_drives:
        p = folder("u99" + tag, name)
        expect(0, "U99%s: %s" % (tag, name), "drive", db, p, name)
        others.append(p)
    expect(0, "U99%s: first backup to Amber" % tag, "backup", db, amber, env=P)
    # Line B: the database file copied aside and used apart.
    dbb = os.path.join(base, "b.brodalf")
    shutil.copyfile(db, dbb)

    def line_b():
        write(os.path.join(src, "ch07.txt"), "only line B knows me\n")
        expect(0, "U99%s: line B scans" % tag, "scan", dbb)
        expect(0, "U99%s: line B backs up to Vault" % tag, "backup", dbb, vault, *others, env=P)
        os.remove(os.path.join(src, "ch07.txt"))
        if b_first:  # an hour before line A goes on
            for d, _, names in os.walk(os.path.join(vault, "BRODALF")):
                for n in names:
                    if n.startswith("catalog-r"):
                        t = os.stat(os.path.join(d, n)).st_mtime - 3600
                        os.utime(os.path.join(d, n), (t, t))

    if b_first:
        line_b()
    # Line A saves on, past line B's revision, to Amber only.
    for i in range(6):
        write(os.path.join(src, "a%d.txt" % i), "line A %d\n" % i)
        expect(0, "U99%s: line A scans" % tag, "scan", db)
    expect(0, "U99%s: line A backs up to Amber" % tag, "backup", db, amber, env=P)
    if not b_first:
        line_b()
    os.rename(amber, amber + ".away")
    for p in others:
        os.rename(p, p + ".away")
    return db, vault, others


NOTE = 'drive "Vault" has a copy of this database that the open one did not save'
MAYBE = 'drive "Vault" has an encrypted copy of this database that the open one has no record of saving'


def commands(db, vault):
    return (["status", db, "Vault"], ["check", db, "Vault"], ["search", db, "ch01"], ["restore-plan", db, "--drive", vault],
            ["versions", db, os.path.join(os.path.dirname(db), "R"), "ch01.txt"])


if want("U99"):
    for tag, enc, b_first in (("", ["--encrypt", "--hide-names"], False), ("e", ["--encrypt"], False),
                              ("t", ["--encrypt", "--hide-names"], True)):
        db, vault, _ = u99_case(tag, enc, b_first)
        before = copies_on(vault)
        # No passphrase at hand: what can be told without it is said.
        for cmd in commands(db, vault):
            expect(None, "U99%s: %s, no passphrase" % (tag, cmd[0]), *cmd,
                   any_=[NOTE if b_first else MAYBE, "brodalf-cli recover " + vault],
                   no_any=MAYBE if b_first else None)
        # With the passphrase given: it is told for sure.
        for cmd in commands(db, vault):
            expect(None, "U99%s: %s, passphrase given" % (tag, cmd[0]), *cmd, env=P,
                   any_=[NOTE, "brodalf-cli recover " + vault], no_any=MAYBE)
        # A backup is told before it writes the stale line's copy there,
        # and leaves line B's copies where they are.
        expect(None, "U99%s: backup to Vault" % tag, "backup", db, vault, env=P, any_=NOTE, no_any=MAYBE)
        after = copies_on(vault)
        if not set(before) <= set(after):
            bad("U99%s: the backup took line B's copies off Vault: %s -> %s" % (tag, before, after))

    # Vault plus a plain drive of line B: both are named.
    db, vault, others = u99_case("p", ["--encrypt", "--hide-names"], False, more_drives=("Blue",))
    blue = others[0]
    os.rename(blue + ".away", blue)
    expect(None, "U99p: status, Vault and Blue, no passphrase", "status", db,
           any_=[MAYBE, 'drive "Blue" has a copy of this database that the open one did not save'])
    expect(None, "U99p: status, Vault and Blue, passphrase", "status", db, env=P,
           any_=[NOTE, 'drive "Blue" has a copy of this database that the open one did not save'], no_any=MAYBE)

    # The open database's own encrypted copy: no note, with or without it.
    base = folder("u99own")
    src = folder("u99own", "R")
    write(os.path.join(src, "x.txt"), "x\n")
    db = os.path.join(base, "o.brodalf")
    expect(0, "U99own: new", "new", db, src)
    expect(0, "U99own: passphrase", "passphrase", db, env={"BRODALF_NEW_PASSPHRASE": PASS})
    expect(0, "U99own: scan", "scan", db)
    v = folder("u99own", "Vault")
    expect(0, "U99own: Vault", "drive", db, v, "Vault", "--encrypt", env=P)
    expect(0, "U99own: backup", "backup", db, v, env=P)
    write(os.path.join(src, "y.txt"), "y\n")
    expect(0, "U99own: scan again", "scan", db)
    for e in (None, P):
        expect(None, "U99own: status", "status", db, "Vault", env=e, no_any=["no record of saving", "did not save"])


# ---- A made-up /sys and /dev/disk/by-uuid (U104, U223) --------------------------------------------
FAKE = os.path.join(WORK, "fakesys")


def block(name, devno, parent=None, sectors=62500000, slaves=()):
    """A block device in the made-up sysfs: a loop disk with no model and
    no serial (no device folder), a partition of one, or a device-mapper
    device standing on others."""
    rel = os.path.join("devices", "virtual", "block", *((parent, name) if parent else (name,)))
    d = os.path.join(FAKE, "sys", rel)
    os.makedirs(d, exist_ok=True)
    write(os.path.join(d, "dev"), devno + "\n")
    write(os.path.join(d, "size"), "%d\n" % sectors)
    if parent:
        write(os.path.join(d, "partition"), "1\n")
    for sl in slaves:
        os.makedirs(os.path.join(d, "slaves"), exist_ok=True)
        os.symlink(os.path.relpath(os.path.join(FAKE, "sys", sl), os.path.join(d, "slaves")), os.path.join(d, "slaves", os.path.basename(sl)))
    links = os.path.join(FAKE, "sys", "dev", "block")
    os.makedirs(links, exist_ok=True)
    os.symlink(os.path.join("..", "..", rel), os.path.join(links, devno))
    return rel


def uuid_link(uuid, kname):
    d = os.path.join(FAKE, "dev", "disk", "by-uuid")
    os.makedirs(d, exist_ok=True)
    p = os.path.join(d, uuid)
    if os.path.lexists(p):
        os.remove(p)
    os.symlink(os.path.join("..", "..", kname), p)


def fresh(name, files=3):
    base = folder(name)
    src = folder(name, "src")
    for i in range(files):
        write(os.path.join(src, "f%d.txt" % i), ("file %d of %s " % (i, name)) * 200)
    db = os.path.join(base, "c.brodalf")
    expect(0, name + ": new", "new", db, src)
    expect(0, name + ": scan", "scan", db)
    return db, base


SHORT0 = "0 of 3 files"
SHORT3 = "3 of 3 files"

# ---- U104: two partitions of one disk with no model, no serial, no volume serial ---------------
if want("U104"):
    block("loop7", "7:16")
    block("loop7p1", "7:17", parent="loop7")
    block("loop7p2", "7:18", parent="loop7")
    db, base = fresh("u104")
    p1, p2 = folder("u104", "duo1"), folder("u104", "duo2")
    SYSDEV[p1], SYSDEV[p2] = "7:17", "7:18"
    expect(0, "U104: set up Duo A", "drive", db, p1, "Duo A", hw=True)
    expect(0, "U104: set up Duo B on the same disk", "drive", db, p2, "Duo B", hw=True,
           any_='is on the same disk as the drive "Duo A"')
    expect(None, "U104: back up to both", "backup", db, p1, p2, hw=True)
    expect(None, "U104: need counts one place", "need", db, hw=True, out=SHORT3, no_out=SHORT0)
    expect(None, "U104: drives says why", "drives", db, hw=True, out='on the same disk as the drive "Duo A"')
    # Duo A away: still one disk.
    os.rename(p1, p1 + ".away")
    expect(None, "U104: Duo A away, need", "need", db, hw=True, out=SHORT3, no_out=SHORT0)
    os.rename(p1 + ".away", p1)

    # The same with LVM or LUKS volumes on the two partitions.
    block("dm-0", "253:0", slaves=[os.path.join("devices", "virtual", "block", "loop7", "loop7p1")])
    block("dm-1", "253:1", slaves=[os.path.join("devices", "virtual", "block", "loop7", "loop7p2")])
    db, base = fresh("u104dm")
    d1, d2 = folder("u104dm", "lv1"), folder("u104dm", "lv2")
    SYSDEV[d1], SYSDEV[d2] = "253:0", "253:1"
    expect(0, "U104dm: set up Lv A", "drive", db, d1, "Lv A", hw=True)
    expect(0, "U104dm: set up Lv B", "drive", db, d2, "Lv B", hw=True, any_='is on the same disk as the drive "Lv A"')
    expect(None, "U104dm: back up to both", "backup", db, d1, d2, hw=True)
    expect(None, "U104dm: need counts one place", "need", db, hw=True, out=SHORT3, no_out=SHORT0)

    # Two partitions of two disks: two places, no warning.
    block("loop8", "7:128")
    block("loop8p1", "7:129", parent="loop8")
    db, base = fresh("u104two")
    t1, t2 = folder("u104two", "one"), folder("u104two", "two")
    SYSDEV[t1], SYSDEV[t2] = "7:17", "7:129"
    expect(0, "U104two: set up One", "drive", db, t1, "One", hw=True)
    expect(0, "U104two: set up Two", "drive", db, t2, "Two", hw=True, no_any="same disk")
    expect(None, "U104two: back up to both", "backup", db, t1, t2, hw=True, no_any="same disk")
    expect(None, "U104two: need counts two places", "need", db, hw=True, out=SHORT0, no_any="same disk")

    # Two folders on one volume that tells nothing: one disk too (critique
    # 0.25.0, 28; they were two drives before).
    db, base = fresh("u104vol")
    v1, v2 = folder("u104vol", "a"), folder("u104vol", "b")
    SYSDEV[v1], SYSDEV[v2] = "7:18", "7:18"
    expect(0, "U104vol: set up A", "drive", db, v1, "A", hw=True)
    expect(0, "U104vol: set up B", "drive", db, v2, "B", hw=True, any_='is on the same disk as the drive "A"')

    # With udev's list of volume UUIDs: one disk too.
    uuid_link("1111-AAAA", "loop7p1")
    uuid_link("2222-BBBB", "loop7p2")
    db, base = fresh("u104uuid")
    u1, u2 = folder("u104uuid", "p1"), folder("u104uuid", "p2")
    SYSDEV[u1], SYSDEV[u2] = "7:17", "7:18"
    expect(0, "U104uuid: set up P1", "drive", db, u1, "P1", hw=True)
    expect(0, "U104uuid: set up P2", "drive", db, u2, "P2", hw=True, any_='is on the same disk as the drive "P1"')
    expect(None, "U104uuid: back up to both", "backup", db, u1, u2, hw=True)
    expect(None, "U104uuid: need counts one place", "need", db, hw=True, out=SHORT3, no_out=SHORT0)
    for k in ("1111-AAAA", "2222-BBBB"):
        os.remove(os.path.join(FAKE, "dev", "disk", "by-uuid", k))
    for p in (p1, p2, d1, d2, t1, t2, v1, v2, u1, u2):
        SYSDEV.pop(p, None)

# ---- U223: a dd clone of a whole-disk volume with no model and no serial -----------------------
# The volume UUID link is udev's: it names one of the two devices that
# share it, and moves to the other at a replug.
if want("U223"):
    block("loop9", "7:144")
    block("loop10", "7:160")
    uuid_link("9C2F06C0-D2FA-412A-904D-0A2D271CCF7F", "loop9")
    db, base = fresh("u223")
    k, c = folder("u223", "kes"), folder("u223", "swift")
    SYSDEV[k], SYSDEV[c] = "7:144", "7:160"
    expect(0, "U223: set up Kestrel", "drive", db, k, "Kestrel", hw=True)
    expect(None, "U223: back up to Kestrel", "backup", db, k, hw=True)
    expect(0, "U223: set up the clone, both plugged in", "drive", db, c, "Swift", hw=True, no_any="same disk")
    expect(None, "U223: back up to Swift", "backup", db, c, hw=True)
    expect(None, "U223: two places", "need", db, hw=True, out=SHORT0)
    # The link now names the clone, as udev may after a replug.
    uuid_link("9C2F06C0-D2FA-412A-904D-0A2D271CCF7F", "loop10")
    expect(None, "U223: back up to both", "backup", db, c, k, hw=True)
    expect(None, "U223: still two places", "need", db, hw=True, out=SHORT0, no_any=["same disk", "taken to be one disk"])
    expect(None, "U223: drives", "drives", db, hw=True, no_out=["taken to be one disk", "same disk"])
    # Kestrel alone, with the link back on it: still two places.
    os.rename(c, c + ".away")
    uuid_link("9C2F06C0-D2FA-412A-904D-0A2D271CCF7F", "loop9")
    expect(None, "U223: Kestrel alone", "need", db, hw=True, no_any="taken to be one disk")
    expect(None, "U223: drives, Kestrel alone", "drives", db, hw=True, no_out="taken to be one disk")
    SYSDEV.pop(k, None)
    SYSDEV.pop(c, None)


if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("all passed")
