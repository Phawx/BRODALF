#!/usr/bin/env python3
"""Disks that keep no change times (FAT32, exFAT): files changed with their
size and date as they were are found by reading them again in turns.

Run as  r8_w2_turns.py <brodalf-cli-hw> <empty work folder>  (POSIX only).
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)
failures = []
KB = 1024
DAY = 86400


class Case:
    def __init__(self, name, files=0, size=20 * KB):
        self.name, self.base = name, os.path.join(WORK, name)
        self.root, self.db, self.drive = self.at("Music"), self.at("a.brodalf"), self.at("Blue")
        self.env = {"BRODALF_TEST_NO_CTIME": "1"}
        os.makedirs(self.root)
        os.makedirs(self.drive)
        for i in range(files):
            self.write("song%02d.mp3" % i, b"ID3" + os.urandom(size - 3), i)

    def bad(self, what, out=""):
        failures.append(self.name)
        print("FAIL %s: %s\n%s" % (self.name, what, out))

    def at(self, p):
        return os.path.join(self.base, p)

    def write(self, rel, data, day=0):
        p = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "wb") as f:
            f.write(data)
        os.utime(p, (1700000000 + day * DAY, 1700000000 + day * DAY))

    def edit(self, rel, at=100, data=b"another artist"):
        """In place, the date put back."""
        p = os.path.join(self.root, rel)
        st = os.stat(p)
        with open(p, "r+b") as f:
            f.seek(at)
            f.write(data)
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))

    def run(self, *a, ok=0):
        e = dict(os.environ, HOME=self.base, BRODALF_STATE=self.base, XDG_STATE_HOME=self.base, BRODALF_LOG=self.at("log"))
        e.update(self.env)
        p = subprocess.run([CLI, *a], cwd=self.base, env=e, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
        if ok is not None and p.returncode != ok:
            self.bad("%s ended with %d, not %d" % (" ".join(a), p.returncode, ok), p.stdout + p.stderr)
        self.out = p.stdout
        return p.stdout + p.stderr

    def scan(self, what, *more, ok=0, **want):
        o = self.run("scan", self.db, "--json", *more, ok=ok)
        d = json.loads(self.out)
        for k, v in want.items():
            if d.get(k) != v:
                self.bad("%s: %s is %r, not %r" % (what, k, d.get(k), v), o)
        return d

    def start(self):
        self.run("new", self.db, self.root)
        self.scan("first scan")
        self.run("drive", self.db, self.drive, "Blue")
        self.run("target", self.db, "1")
        self.run("backup", self.db, "Blue")

    def restored(self, what):
        out = self.at("out")
        shutil.rmtree(out, ignore_errors=True)
        self.run("restore", self.db, out, "--drive", self.drive)
        for top, _, names in os.walk(self.root):
            for n in names:
                p = os.path.join(top, n)
                q = os.path.join(out, os.path.relpath(p, self.root))
                if not os.path.exists(q) or open(p, "rb").read() != open(q, "rb").read():
                    self.bad("%s: %s is not restored as it is" % (what, os.path.relpath(p, self.root)))


# A small disk: every file is read again by each scan, so every edit is found
# by the next one, and there is nothing a scan does not see.
c = Case("small", 20)
c.write("Vault", os.urandom(5 << 20))
c.write("table.csv", b"1,2,3\n" * 1000)
c.start()
was = open(os.path.join(c.root, "song03.mp3"), "rb").read()
revision = c.run("status", c.db)
c.scan("nothing changed", files_changed=0, files_compared_by_date=0)
c.edit("song03.mp3")
c.edit("Vault", 1 << 20, os.urandom(1 << 20))
c.edit("table.csv", 6, b"7,8,9")
o = c.run("backup", c.db, "Blue", "--scan")
for w in ("3 files changed, though their size and date are as they were", "Music/song03.mp3", "Music/Vault", "the disk may be failing", "3 copied"):
    if w not in o:
        c.bad("the backup does not say %r" % w, o)
if "damage" in o or "compared by size and date" in o:
    c.bad("an edit is called damage, or something is said to be missed", o)
c.scan("said once", files_changed=0)
c.run("need", c.db)
if "exFAT" in c.run("roots", c.db):
    c.bad("roots says that a scan misses something", c.out)
c.restored("edited with the date kept")
# What it held before stays, and comes back.
c.run("versions", c.db, "Music", "song03.mp3")
c.run("restore-version", c.db, "Music", "song03.mp3", "1", c.at("before"), "--drive", c.drive)
got = [open(os.path.join(t, n), "rb").read() for t, _, ns in os.walk(c.at("before")) for n in ns]
if got != [was]:
    c.bad("the contents before do not come back")
# A scan that reads every file says the same, and ends with 2.
c.edit("song04.mp3")
o = c.run("scan", c.db, "--bitrot", ok=2)
if "1 file changed, though its size and date are as they were" not in o or "no damaged files" in o:
    c.bad("the scan for damage", o)
if "has a good copy" in o or "1 of" not in c.run("need", c.db, ok=2):
    c.bad("need does not count it", c.out)

# A bigger one: some files at each scan, those that waited longest first, and
# until a scan has read all, it says what it cannot see.
c = Case("turns", 40)
c.write("My Volume", os.urandom(512 * KB))
c.env["BRODALF_TEST_TURN"] = str(5 * (20 + 256) * KB) # five songs
c.start()
c.edit("song20.mp3")
c.edit("My Volume", 5000)
d = c.scan("first turn")
if not 35 <= d["files_compared_by_date"] <= 38: # the container may take the turn of some
    c.bad("first turn: %d files not read" % d["files_compared_by_date"])
if [f["path"] for f in d.get("changed_with_date_kept", []) if f["path"] == "My Volume"] != ["My Volume"]:
    c.bad("a container is not read at each scan: %r" % d.get("changed_with_date_kept"))
found = d["files_changed"] - 1
o = c.run("scan", c.db)
if "35 files on a disk that does not note when a file is changed (exFAT, FAT32) were only compared by size and date" not in o:
    c.bad("the scan does not say what it misses", o)
found += "song20.mp3" in o
o = c.run("roots", c.db)
if "35 files were only compared by size and date" not in o:
    c.bad("roots does not say what a scan misses", o)
if "only compared by size and date" not in c.run("need", c.db, ok=None):
    c.bad("need does not say it", c.out)
for i in range(6):
    found += c.scan("turn %d" % (i + 3), files_compared_by_date=35)["files_changed"]
if found != 1:
    c.bad("all had their turn in 8 scans, and the edit was found %d times" % found)
c.run("backup", c.db, "Blue")
c.restored("in turns")

# However big: each file within a month, no more than a quarter at one scan.
c = Case("month", 60, 300 * KB)
c.env["BRODALF_TEST_TURN"] = "1"
c.start()
c.env["BRODALF_TEST_CLOCK"] = str(DAY)
d = c.scan("a day later")
if not 55 <= d["files_compared_by_date"] <= 58:
    c.bad("a day later, %d of 60 files were not read" % d["files_compared_by_date"])
for i in range(60):
    c.edit("song%02d.mp3" % i)
changed = 0
for week in range(1, 6):
    c.env["BRODALF_TEST_CLOCK"] = str(DAY + 7 * DAY * week)
    d = c.scan("week %d" % week, ok=None)
    if d["files_seen"] - d["files_compared_by_date"] > 16:
        c.bad("week %d: %d files read at one scan" % (week, d["files_seen"] - d["files_compared_by_date"]))
    changed += d["files_changed"]
if changed != 60:
    c.bad("five weekly scans found %d of 60 edits" % changed)

# Only encrypted containers and virtual disks are read every time, by what is
# in them.
c = Case("kinds")
kinds = {
    "holiday": os.urandom(256 * KB), "disk one": b"\xeb\x58\x90" + bytes(507) + b"\x55\xaa" + bytes(256 * KB - 512), "vm": b"KDMV" + bytes(256 * KB - 4),
    "fixed": bytes(256 * KB - 512) + b"conectix" + bytes(504), "luks": b"LUKS\xba\xbe" + bytes(256 * KB - 6), "small.HC": b"few",
}
others = {
    "film.mp4": b"\0\0\0 ftypisom" + os.urandom(256 * KB - 12), "a.zip": b"PK\x03\x04" + os.urandom(256 * KB - 4), "b.db": b"SQLite format 3\0" + bytes(256 * KB - 16),
    "odd": os.urandom(256 * KB + 100), "notes": b"some words of mine\n" * 14000,
}
for n, b in dict(kinds, **others).items():
    c.write(n, b[:len(b) // 512 * 512] if n == "notes" else b)
c.env["BRODALF_TEST_TURN"] = "-1"
c.start()
for n in list(kinds) + list(others):
    c.edit(n, 0 if n == "small.HC" else 600, b"new" if n == "small.HC" else b"used")
d = c.scan("used", files_compared_by_date=len(others))
if sorted(f["path"] for f in d.get("changed_with_date_kept", [])) != sorted(kinds):
    c.bad("read every time: %r" % d.get("changed_with_date_kept"))

# A disk that keeps change times reads nothing twice, and says nothing.
c = Case("others", 5)
c.env = {}
c.start()
c.scan("again", bytes_hashed=0, files_compared_by_date=0)
c.edit("song01.mp3")
o = c.run("scan", c.db)
if "1 changed" not in o or "though" in o:
    c.bad("on a disk with change times", o)

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
