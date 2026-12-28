#!/usr/bin/env python3
"""A copy once seen missing or damaged is tried again by a restore, and one
that cannot be read is told apart from a damaged one (round 5, q2).

back      a folder of the drive away for a moment: the restore, its plan and
          restore-version bring back every file, and say nothing is gone.
newest    the newest version is given, not an older one, a lost drive's or one
          of a drive not plugged in.
damaged   one that is damaged all the same gives no wrong byte.
quiet     no marked copy is read where a good one is plugged in.
catchup   catch-up brings files up to date from such copies.
errors    copies that give read errors: own words and count in check, verify,
          status, drives, need, versions; no ransomware; another drive is
          named, never this one; a check that reads them all takes it back.
fallback  a restore past such a copy, and a backup that writes it again.
locked    encrypted copies marked missing wait for the passphrase, and are not
          called gone.

Run as  r5_q2_marked.py <brodalf-cli-hw> <empty work folder>  (POSIX only).
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI, WORK = map(os.path.abspath, sys.argv[1:3])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
BASE = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
BASE.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE, TMPDIR=STATE, HOME=STATE)
NAMES = ("Red", "Blue", "Green")
JPG = {"BRODALF_TEST_COPY_UNREADABLE": "/Red/|.jpg"}
ALIKE = "found damaged, missing or unreadable"


def bad(what):
    failures.append(what)
    print("FAIL:", what[:3000])


class World:
    def __init__(self, name, files, target=1, drives=("Red",)):
        self.w = os.path.join(WORK, name)
        self.pc, self.plug, self.off = (os.path.join(self.w, x) for x in ("pc", "plug", "drawer"))
        for d in (self.pc, self.plug, self.off):
            os.makedirs(d)
        self.docs = os.path.join(self.pc, "Docs")
        for rel, text in files.items():
            self.write(rel, text)
        hw, vol = ["%s=PC disk|S6Z1NJ0W1234|500000000000|aaaa-0001|0|d0" % self.pc], []
        for i, d in enumerate(NAMES):
            p = os.path.join(self.plug, d)
            hw.append("%s=WD %s|WX-%d%d%d%d%d%d|100000000|v%d|%d|id%d" % (p, d, i, i, i, i, i, i, i, i + 1, i))
            vol.append(p)
        self.env = dict(BASE, BRODALF_TEST_HW=";".join(hw), BRODALF_TEST_VOLUMES=";".join(vol), BRODALF_TEST_MOUNTS=self.plug,
                        BRODALF_TEST_SPACE=";".join("%s=100000000" % v for v in vol))
        self.db = os.path.join(self.w, "f.brodalf")
        self.run(0, "new", self.docs)
        self.run(0, "option", "reserve_mb", "1")
        self.run(0, "target", str(target))
        self.run(0, "scan")
        for d in drives:
            os.makedirs(os.path.join(self.plug, d))
            self.run(0, "drive", os.path.join(self.plug, d), d)

    def write(self, rel, text):
        p = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(text)

    def copy(self, drive, rel):
        return glob.glob(os.path.join(self.plug, drive, "BRODALF", "*-*", "Docs", rel))[0]

    def flip(self, drive, rel):
        """One byte changed, size and date as they were; done twice, it is right again."""
        p = self.copy(drive, rel)
        st = os.stat(p)
        with open(p, "r+b") as f:
            c = f.read(1)
            f.seek(0)
            f.write(bytes([c[0] ^ 1]))
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))

    def folder_away(self, drive, rel, cmd=("status",)):
        """A folder of the drive is not on it while a command looks. (Under
        another name on it, it is found, and all its copies count again at once
        when it has its own back: r11_z1_drives.py.)"""
        p, out = self.copy(drive, rel), os.path.join(self.off, "folder-x")
        os.rename(p, out)
        self.run(None, *cmd, has="gone")
        os.rename(out, p)

    def unplug(self, d):
        os.rename(os.path.join(self.plug, d), os.path.join(self.off, d))

    def tree(self, at):
        out = {}
        for top, _, names in os.walk(os.path.join(self.w, at)):
            for n in names:
                p = os.path.join(top, n)
                with open(p) as f:
                    out[os.path.relpath(p, os.path.join(self.w, at))] = f.read()
        return out

    def run(self, code, *a, has=(), lacks=(), env=None):
        r = subprocess.run([CLI, a[0], self.db, *a[1:]], env=dict(self.env, **(env or {})), cwd=self.w, stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, timeout=300)
        out = r.stdout + r.stderr
        if code is not None and r.returncode != code:
            bad("%s: %s ends with %d, not %d\n%s" % (os.path.basename(self.w), " ".join(a), r.returncode, code, out))
        for t in [has] if isinstance(has, str) else has:
            if t not in out:
                bad("%s: %s does not say %r\n%s" % (os.path.basename(self.w), " ".join(a), t, out))
        for t in [lacks] if isinstance(lacks, str) else lacks:
            if t in out:
                bad("%s: %s says %r\n%s" % (os.path.basename(self.w), " ".join(a), t, out))
        self.out = r.stdout
        return out

    def json(self, code, *a, env=None):
        self.run(code, *a, "--json", env=env)
        try:
            return json.loads(self.out)
        except ValueError:
            bad("%s: %s --json is no JSON\n%s" % (os.path.basename(self.w), " ".join(a), self.out))
            return {}


def same(w, at, want, what):
    got = w.tree(at)
    if got != want:
        bad("%s: %s: missing %s, wrong %s, more %s" % (os.path.basename(w.w), what, sorted(set(want) - set(got))[:5],
                                                       [k for k in want if k in got and got[k] != want[k]][:5], sorted(set(got) - set(want))[:5]))


FILES = {**{"Trip/p%d.jpg" % i: "picture %d" % i for i in range(1, 16)}, **{"d%d.txt" % i: "document %d" % i for i in range(1, 16)}}
GONE = ("no good copy", "damaged or missing", ALIKE, "older version")

# ---- back ------------------------------------------------------------------------------------
w = World("back", FILES)
w.run(0, "backup", "Red")
w.folder_away("Red", "Trip")
w.run(None, "status", has="15 copies missing or damaged")
# The plan only reads the database, and what it found is kept all the same.
w.run(0, "restore-plan", has=["Red: 30 files", "30 files to restore, 0 with no copy anywhere"], lacks=GONE)
w.run(None, "status", lacks="missing or damaged", has="up to date:    30 files")
w.folder_away("Red", "Trip")
w.run(0, "restore", "out", has="30 restored", lacks=GONE)
same(w, "out", FILES, "a restore after a folder was away")
w.run(None, "status", lacks="missing or damaged")
w.folder_away("Red", "Trip")
w.run(0, "restore-version", "Docs", "Trip/p3.jpg", "1", "one", lacks=GONE)
same(w, "one", {"p3.jpg": "picture 3"}, "one version of a file")
w.run(0, "restore", "part", "--path", "Trip/p4.jpg", lacks=GONE)
if w.json(0, "status")[0].get("copies_bad") != 13:
    bad("back: a restore of one file tried the copies of others: %s" % w.out)

# ---- newest ----------------------------------------------------------------------------------
w = World("newest", FILES, target=2, drives=("Red", "Blue"))
w.run(0, "backup", "Red")
new = {k: v + ", edited" if k.startswith("Trip") else v for k, v in FILES.items()}
for k in new:
    w.write(k, new[k])
w.run(None, "backup", "Red", "--scan", "--accept-changes")
w.run(None, "backup", "Blue")
v = glob.glob(os.path.join(w.plug, "Red", "BRODALF", "*-*", ".versions"))[0]
os.rename(v, v + "-x")
w.run(None, "status", has="gone")
os.rename(v + "-x", v)
w.unplug("Blue")
w.run(0, "restore", "away", has="30 restored", lacks=GONE + ("not connected\n",))
same(w, "away", new, "with the other copy on a drive not plugged in")
os.rename(v, v + "-x")
w.run(None, "status", has="gone")
os.rename(v + "-x", v)
w.run(0, "drive-lost", "Blue", "lost", "--yes")
w.run(0, "restore-plan", has="Red: 30 files", lacks=GONE + ("marked lost",))
w.run(0, "restore", "lost", has="30 restored", lacks=GONE + ("marked lost",))
same(w, "lost", new, "with the other copy on a lost drive")

# ---- damaged ---------------------------------------------------------------------------------
w = World("damaged", FILES)
w.run(0, "backup", "Red")
w.flip("Red", "d1.txt")
w.flip("Red", "d2.txt")
w.run(2, "check", "Red", has="2 damaged")
w.flip("Red", "d2.txt")  # right again
w.run(2, "restore-plan", has="1 with no good copy left")
w.run(2, "restore", "out", has=["29 restored", "1 with no good copy left", "d1.txt"])
same(w, "out", {k: v for k, v in FILES.items() if k != "d1.txt"}, "one damaged for good")

# ---- quiet -----------------------------------------------------------------------------------
w = World("quiet", FILES, target=2, drives=("Red", "Blue"))
w.run(None, "backup", "Red")
w.run(0, "backup", "Blue")
w.folder_away("Red", "Trip")
w.run(0, "restore", "out", has="30 restored", lacks=GONE)
if [d["copies_bad"] for d in w.json(None, "status") if d["label" if "label" in d else "drive"] == "Red"] != [15]:
    bad("quiet: copies were read that made no difference: %s" % w.out)

# ---- catchup ---------------------------------------------------------------------------------
w = World("catchup", FILES)
w.run(0, "backup", "Red")
first = w.db
shutil.copytree(w.docs, w.docs + ".old")
new = {k: v + ", edited" if k.startswith("Trip") else v for k, v in FILES.items()}
for k in new:
    w.write(k, new[k])
w.run(None, "backup", "Red", "--scan", "--accept-changes")
shutil.rmtree(w.docs)
os.rename(w.docs + ".old", w.docs)
r = subprocess.run([CLI, "recover", os.path.join(w.plug, "Red"), os.path.join(w.w, "n.brodalf")], env=w.env, cwd=w.w, stdin=subprocess.DEVNULL,
                   capture_output=True, text=True, timeout=300)
if r.returncode:
    bad("catchup: recover: " + r.stdout + r.stderr)
w.db = os.path.join(w.w, "n.brodalf")
w.run(None, "scan")
v = glob.glob(os.path.join(w.plug, "Red", "BRODALF", "*-*", ".versions"))[0]
os.rename(v, v + "-x")
w.run(None, "status", has="gone")
os.rename(v + "-x", v)
w.run(None, "catch-up")
got = w.tree("pc/Docs")
if got != new:
    bad("catchup: not brought up to date: %s\n%s" % ([k for k in new if got.get(k) != new[k]][:5], w.out))

# ---- errors ----------------------------------------------------------------------------------
ERR = ["gives read errors"]
NOT = ("ransomware", "damaged on", "15 damaged", "clean")
w = World("errors", FILES, target=2, drives=("Red", "Blue"))
w.run(None, "backup", "Red")
w.run(0, "backup", "Blue")
out = w.run(2, "check", "Red", env=JPG, has=["could not be read from the drive: Docs/Trip/p1.jpg", "15 read back ok, 0 damaged, 0 missing, 15 could not be read",
                                             "\"Red\" gives read errors: do not rely on it, and back up to another drive"], lacks=NOT + ("the next backup to this drive",))
j = w.json(2, "check", "Red", env=JPG)
if (j.get("unreadable"), j.get("damaged"), j.get("gives_read_errors")) != (15, 0, True):
    bad("errors: check --json: %s" % j)
w.run(2, "verify", "Red", env=JPG, has="15 could not be read", lacks=NOT)
w.run(None, "status", env=JPG, has=["15 copies could not be read when last looked at", "it gives read errors: do not rely on it", "found copies it could not read"],
      lacks=("missing or damaged when", "found damaged or missing", "ransomware"))
w.run(None, "drives", env=JPG, has=["[gives read errors: do not rely on it", "15 copies that could not be read"], lacks="found damaged")
w.run(None, "versions", "Docs", "Trip/p1.jpg", env=JPG, has="on Red (could not be read")
w.run(2, "need", env=JPG, has=["\"Red\" would help, but it gives read errors", "set up another drive"], lacks=("backup %s" % w.db, "ransomware"))
w.run(2, "at-risk", env=JPG, has=["15 of 30 files are short of it", "gives read errors: do not rely on it, use another drive"])
os.makedirs(os.path.join(w.plug, "Green"))
w.run(0, "drive", os.path.join(w.plug, "Green"), "Green", env=JPG)
w.run(2, "need", env=JPG, has=["Green: would help 15 files", "\"Red\" gives read errors"], lacks=("backup %s \"Red\"" % w.db,))
if w.json(2, "need", env=JPG).get("plug_in", {}).get("drive") != "Green":
    bad("errors: need --json names %s" % w.out)
# The drive on another cable reads well: a check of every copy says so.
w.run(0, "check", "Red", has=["\"Red\" gave read errors before; now every copy on it could be read", "30 read back ok"], lacks="gives read errors")
w.run(None, "status", lacks=("could not be read", "gives read errors"))
w.run(0, "need", lacks="read errors")

# The quick look of any command.
w = World("look", {"p%d.jpg" % i: "picture %d" % i for i in range(1, 6)})
w.run(0, "backup", "Red")
w.run(None, "status", env=JPG, has=["could not be read just now", "gives read errors"], lacks=("damaged", "ransomware", "hit"))

# ---- fallback --------------------------------------------------------------------------------
w = World("fallback", FILES)
w.run(0, "backup", "Red")
w.write("Trip/p1.jpg", "picture 1, edited")
w.run(0, "backup", "Red", "--scan")
# The newest cannot be read; the older one is at the usual place, so by name both cannot.
w.run(2, "restore", "none", env=JPG, has=["15 restored", "the copy on \"Red\" could not be read", "\"Red\" gives read errors"], lacks=("is damaged", "is missing"))
w.run(None, "status", has=" copies could not be read when", lacks="missing or damaged when")
want = dict(FILES, **{"Trip/p1.jpg": "picture 1, edited"})
w.run(0, "restore", "all", lacks=GONE)
same(w, "all", want, "the drive reads well again")
# A backup finds them again rather than writing them once more...
w.run(2, "check", "Red", env=JPG)
w.run(0, "backup", "Red", has="copies marked missing or unreadable are there again as they were", lacks="aside")
# ... and moves aside those it still cannot read.
w.run(2, "check", "Red", env=JPG)
w.run(None, "backup", "Red", env=JPG, has="the copy that could not be read was moved aside", lacks="found damaged was moved")

# ---- locked ----------------------------------------------------------------------------------
KEY = {"BRODALF_PASSPHRASE": "correct horse battery", "BRODALF_NEW_PASSPHRASE": "correct horse battery"}
w = World("locked", FILES, drives=())
os.makedirs(os.path.join(w.plug, "Red"))
w.run(0, "drive", os.path.join(w.plug, "Red"), "Red", "--encrypt", env=KEY)
w.run(0, "backup", "Red", env=KEY)
w.folder_away("Red", "Trip")
w.run(None, "restore-plan", has="15 copies found damaged, missing or unreadable before were not read again here")
w.run(2, "restore", "none", has="files are only on encrypted copies", lacks=("no good copy", "every copy"))
w.run(0, "restore", "out", env=KEY, has="30 restored", lacks=GONE)
same(w, "out", FILES, "encrypted copies once the passphrase is there")

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
