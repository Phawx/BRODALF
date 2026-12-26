#!/usr/bin/env python3
"""The command line around BRODALF's own database file: another command's
save is never undone, a database on a disk that is not there is not taken
for lost, a backup that could not save the PC's database does not blame
the drive, a drive that opens only with the earlier passphrase is said to
wherever it is shown, a damaged old copy is no "older copy" recovered, and
a file is found by its full path.

Run as  r1_e4_cli.py <brodalf-cli> <empty work folder> <fail_io library>
        <kill_at_rename library> [name ...]  (Linux).
"""
import json
import os
import re
import shutil
import subprocess
import sys
import time

CLI, WORK, FAIL, KILL = (os.path.abspath(a) for a in sys.argv[1:5])
ONLY = set(sys.argv[5:])
failures = []

shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF") and k != "LD_PRELOAD"}
ENV.update(BRODALF_LOG=WORK + "/state/brodalf.log", BRODALF_STATE=WORK + "/state", TMPDIR=WORK + "/tmp", HOME=WORK + "/home")
for d in ("state", "tmp", "home"):
    os.makedirs(WORK + "/" + d)


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def run(*args, **env):
    p = subprocess.run([CLI] + list(args), cwd=WORK, env=dict(ENV, **env), stdin=subprocess.DEVNULL, capture_output=True,
                       text=True, timeout=180)
    return p.returncode, p.stdout + p.stderr


def expect(code, args, has=(), lacks=(), **env):
    rc, o = run(*args, **env)
    what = " ".join(args)
    if code is not None and rc != code:
        bad("%s: exit %d, not %d\n%s" % (what, rc, code, o))
    flat = " ".join(o.split())
    for h in has:
        if h not in flat:
            bad("%s: lacks %r\n%s" % (what, h, o))
    for l in lacks:
        if l in flat:
            bad("%s: has %r\n%s" % (what, l, o))
    return o


def write(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def setup(tag, drives=("Amber",), flags=(), **env):
    b = os.path.join(WORK, tag)
    db = b + "/c.brodalf"
    for i in range(4):
        write(b + "/Home/f%d.txt" % i, "%s %d" % (tag, i))
    expect(0, ["new", db, b + "/Home"])
    if env:
        expect(0, ["passphrase", db], **env)
    expect(0, ["scan", db], **env)
    for d in drives:
        os.makedirs(b + "/" + d)
        expect(0, ["drive", db, b + "/" + d, d, *flags], **env)
        expect(0, ["backup", db, b + "/" + d], **env)
    return b, db


def lock_first():
    """A command that waits for the lock while another saves reads what the
    other saved."""
    b, db = setup("lock", drives=())
    slow = subprocess.Popen([CLI, "skip", db, "--add", "AAA"], cwd=WORK, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            env=dict(ENV, LD_PRELOAD=FAIL, SLOW_AT_OPEN="c.brodalf.lock", SLOW_MS="1500"))
    time.sleep(0.5)
    expect(0, ["skip", db, "--add", "BBB"])
    if slow.wait(60) != 0:
        bad("the slow command failed")
    expect(0, ["skip", db], has=["AAA", "BBB"])
    # The same for two that make one: the second does not write over the first's.
    new = b + "/n.brodalf"
    slow = subprocess.Popen([CLI, "new", new, b + "/Home"], cwd=WORK, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            stderr=subprocess.DEVNULL,
                            env=dict(ENV, LD_PRELOAD=FAIL, SLOW_AT_OPEN="n.brodalf.lock", SLOW_MS="1500"))
    time.sleep(0.5)
    write(b + "/Other/x.txt", "x")
    expect(0, ["new", new, b + "/Other"])
    if slow.wait(60) == 0:
        bad("both commands made the database")
    expect(0, ["roots", new], has=["Other"], lacks=["Home"])


def disk_gone():
    """A database on a disk that is not mounted: not lost, exit 4."""
    if not os.path.isdir("/media"):
        return
    path = "/media/nobody-e4/STICK/d.brodalf"
    o = expect(4, ["status", path], has=["is on /media/nobody-e4/STICK, which is not there now: plug in the disk"],
               lacks=["To start a new one", "error report"])
    if o.index("plug in") > o.index("recover"):
        bad("recovery is offered before plugging the disk in")
    expect(4, ["new", path, WORK], has=["/media/nobody-e4/STICK is not there now", "nothing was made"])
    b, db = setup("gone")
    expect(4, ["recover", b + "/Amber", path], has=["is not there now", "Nothing was made"])
    # Elsewhere a file that is not there is just that.
    expect(1, ["status", b + "/none.brodalf"], has=["there is no database at"])


def not_the_drive():
    """The PC's database could not be saved at the end of a backup."""
    b, db = setup("blame")
    write(b + "/Home/new.txt", "new")
    expect(0, ["scan", db])
    o = expect(1, ["backup", db, b + "/Amber"], has=["the database could not be written", "back up again"],
               lacks=["the drive is write-protected", "it is read-only", "make it writable"], LD_PRELOAD=FAIL, FAIL_WRITE="/blame/c.brodalf-wal",
               FAIL_WRITE_AFTER="/Home/new.txt", FAIL_ERRNO="EACCES")
    o = expect(0, ["status", db], has=["counts as backed up now"], lacks=["no permission to write"])
    expect(0, ["backup", db, b + "/Amber"])


NEW = {"BRODALF_PASSPHRASE": "first pass phrase", "BRODALF_NEW_PASSPHRASE": "second pass phrase"}
ONLY_EARLIER = "opens only with the earlier passphrase until its next backup"


def says_earlier(db, drive, yes, now="second pass phrase"):
    """Every view says whether the drive opens only with the earlier one."""
    e = {"BRODALF_PASSPHRASE": now}
    for args in (["status", db, drive], ["drives", db], ["need", db]):
        o = expect(None, args, **e)
        part = o
        if args[0] == "drives":
            part = next(p for p in o.split("\n\n") if p.lstrip().startswith(drive))
        elif args[0] == "need":
            part = " ".join(l for l in o.splitlines() if drive in l)
        if (ONLY_EARLIER in " ".join(part.split())) != yes:
            bad("%s: %s %r about %s\n%s" % (args[0], "lacks" if yes else "has", ONLY_EARLIER, drive, o))
    st = json.loads(run("status", db, "--json", **e)[1].splitlines()[0])
    st = {d["drive"] if "drive" in d else d["name"]: d for d in st}
    if st[drive]["opens_with_earlier_passphrase"] != yes:
        bad("status --json: opens_with_earlier_passphrase of %s is not %s" % (drive, yes))


def earlier_passphrase():
    b, db = setup("pass", ("Amber", "Birch"), ("--encrypt",), BRODALF_PASSPHRASE="first pass phrase", BRODALF_NEW_PASSPHRASE="first pass phrase")
    os.rename(b + "/Birch", b + "/boxed")
    expect(0, ["passphrase", db, "--drive", b + "/Amber"], has=['"Birch"', "Keep both passphrases"], **NEW)
    says_earlier(db, "Birch", True)
    says_earlier(db, "Amber", False)
    sheet = b + "/sheet.html"
    expect(0, ["sheet", db, sheet], BRODALF_PASSPHRASE="second pass phrase")
    rows = {re.search("<b>(.*?)</b>", r).group(1): r for r in open(sheet).read().split("<tr>") if "<b>" in r}
    if ONLY_EARLIER not in rows["Birch"] or ONLY_EARLIER in rows["Amber"]:
        bad("the recovery sheet does not say which drive opens only with the earlier passphrase")
    # The way out it gives works.
    os.rename(b + "/boxed", b + "/Birch")
    expect(0, ["backup", db, b + "/Birch"], BRODALF_PASSPHRASE="second pass phrase")
    says_earlier(db, "Birch", False)


def earlier_on_plain_drive():
    """A plain drive with the copies of an encrypted folder: the key in its
    copy of the database is locked by the passphrase of its time too."""
    b, db = setup("plain", ("Amber",))
    expect(0, ["passphrase", db], BRODALF_NEW_PASSPHRASE="first pass phrase")
    expect(0, ["backup", db, b + "/Amber"], BRODALF_PASSPHRASE="first pass phrase")
    expect(0, ["passphrase", db], lacks=[ONLY_EARLIER], **NEW)  # nothing encrypted on it
    says_earlier(db, "Amber", False)
    write(b + "/Home/Secret/s.txt", "s")
    e = {"BRODALF_PASSPHRASE": "second pass phrase"}
    expect(0, ["scan", db], **e)
    expect(0, ["encrypt-folder", db, "Home/Secret"], **e)
    expect(0, ["backup", db, b + "/Amber"], **e)
    says_earlier(db, "Amber", False)
    os.rename(b + "/Amber", b + "/boxed")
    expect(0, ["passphrase", db], has=[ONLY_EARLIER], BRODALF_PASSPHRASE="second pass phrase", BRODALF_NEW_PASSPHRASE="third pass phrase")
    says_earlier(db, "Amber", True, "third pass phrase")
    os.rename(b + "/boxed", b + "/Amber")
    says_earlier(db, "Amber", True, "third pass phrase")  # read from the drive itself


def earlier_after_kill():
    """Killed once the database has the new passphrase, before a drive's copy does."""
    b, db = setup("kill", ("Amber",), ("--encrypt",), BRODALF_PASSPHRASE="first pass phrase", BRODALF_NEW_PASSPHRASE="first pass phrase")
    rc, o = run("passphrase", db, "--drive", b + "/Amber", LD_PRELOAD=KILL, KILL_AT_RENAME="*/Amber/BRODALF/", **NEW)
    if rc != -9:
        bad("the command was not killed (exit %d)\n%s" % (rc, o))
    says_earlier(db, "Amber", True)


def earlier_after_refusal():
    """A drive that refused the new copy: no backup's copy failed."""
    b, db = setup("full", ("Amber",), ("--encrypt",), BRODALF_PASSPHRASE="first pass phrase", BRODALF_NEW_PASSPHRASE="first pass phrase")
    time.sleep(0.01)
    expect(None, ["passphrase", db, "--drive", b + "/Amber"], LD_PRELOAD=FAIL, FAIL_OPEN="*/Amber/BRODALF/", **NEW)
    says_earlier(db, "Amber", True)
    expect(0, ["status", db, "Amber"], has=["the latest change to the database could not be copied to it"],
           lacks=["knows what that backup copied"], BRODALF_PASSPHRASE="second pass phrase")


def damaged_old_copy():
    b, db = setup("old")
    for i in range(2):
        write(b + "/Home/more%d.txt" % i, "more")
        expect(0, ["scan", db])
        expect(0, ["backup", db, b + "/Amber"])
    folder = b + "/Amber/BRODALF/" + next(d for d in os.listdir(b + "/Amber/BRODALF") if len(d) == 36)
    copies = sorted(f for f in os.listdir(folder) if re.match(r"catalog-r\d+-[0-9a-f]{8}\.brodalf$", f))

    def damage(name):
        p = folder + "/" + name
        st = os.stat(p)
        data = bytearray(open(p, "rb").read())
        for i in range(len(data) // 3, len(data) // 3 + 32):  # one bit alone may carry nothing
            data[i] ^= 0x5A
        open(p, "wb").write(data)
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))

    damage(copies[0])
    expect(0, ["recover", b + "/Amber", b + "/r1.brodalf"], has=["does not open", "it is not needed", copies[-1]],
           lacks=["trying an older copy", "did not open, so this is"])
    damage(copies[-1])
    expect(0, ["recover", b + "/Amber", b + "/r2.brodalf"], has=["trying an older copy", copies[-2]])


def full_paths():
    b, db = setup("paths")
    f = b + "/Home/f1.txt"
    want = expect(0, ["versions", db, "Home/f1.txt"])
    if expect(0, ["versions", db, f]) != want or expect(0, ["versions", db, "paths/Home/f1.txt"]) != want:
        bad("versions of the full path is not that of ROOT/PATH")
    expect(1, ["versions", db, "home/f1.txt"], has=['no backup root is named "home": did you mean "Home/f1.txt"?'], lacks=["It takes"])
    expect(1, ["versions", db, b + "/elsewhere/f1.txt"], has=["is in no backup root"])
    expect(0, ["star", db, b + "/Home"])
    expect(0, ["stars", db], has=["Home"])
    out = b + "/out"
    expect(0, ["restore", db, out, "--path", f, "--drive", b + "/Amber"])
    if not any("f1.txt" in fs for _, _, fs in os.walk(out)) or any("f2.txt" in fs for _, _, fs in os.walk(out)):
        bad("restore --path with a full path gave something else")


for t in (lock_first, disk_gone, not_the_drive, earlier_passphrase, earlier_on_plain_drive, earlier_after_kill, earlier_after_refusal, damaged_old_copy,
          full_paths):
    if not ONLY or t.__name__ in ONLY:
        t()
print("%d failed" % len(failures) if failures else "all passed")
sys.exit(1 if failures else 0)
