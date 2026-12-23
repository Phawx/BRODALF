#!/usr/bin/env python3
"""One command never takes back what another one said (round 3, m1).

kept      a copy found damaged by a command that only looks no longer counts
          for the next one either; with the database in use or not writable,
          that is said, and nothing waits.
deleted   restore --deleted names what it cannot bring back, takes contents
          from another file's copy, and deleted says the same.
plans     restore-plan ends as the restore will, and neither says that every
          file is as it was when some are not.
places    whose copies count: text and JSON.
damaged   a damaged copy here, a good one in the drawer.
texts     files that do not fit, ages, files no scan could read, a lost drive.

Run as  r3_m1_cli.py <brodalf-cli-hw> <empty work folder> <libclock.so>  (POSIX only).
"""
import fcntl
import glob
import json
import os
import re
import shutil
import subprocess
import sys
import time

CLI, WORK, CLOCK = map(os.path.abspath, sys.argv[1:4])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
BASE = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
BASE.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE, TMPDIR=STATE, HOME=STATE)
PASS = {"BRODALF_PASSPHRASE": "longenough1", "BRODALF_NEW_PASSPHRASE": "longenough1"}
NAMES = ("One", "Two", "Cloud")


def bad(what):
    failures.append(what)
    print("FAIL:", what[:3000])


class World:
    def __init__(self, name, files, target=1, drives=("One",), space=100000000):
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
                        BRODALF_TEST_SPACE=";".join("%s=%d" % (v, space) for v in vol))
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

    def remove(self, *rels):
        for r in rels:
            os.remove(os.path.join(self.docs, r))

    def copy(self, drive, rel):
        return glob.glob(os.path.join(self.plug, drive, "BRODALF", "*-*", "Docs", rel))[0]

    def flip(self, drive, rel):
        """One byte changed, size and date as they were."""
        p = self.copy(drive, rel)
        st = os.stat(p)
        with open(p, "r+b") as f:
            c = f.read(1)
            f.seek(0)
            f.write(bytes([c[0] ^ 1]))
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))

    def unplug(self, d):
        os.rename(os.path.join(self.plug, d), os.path.join(self.off, d))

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
        self.code = r.returncode
        self.out = r.stdout
        return out

    def json(self, code, *a, env=None):
        self.run(code, *a, "--json", env=env)
        try:
            return json.loads(self.out)
        except ValueError:
            bad("%s: %s --json is no JSON\n%s" % (os.path.basename(self.w), " ".join(a), self.out))
            return {}


def digest(p):
    with open(p, "rb") as f:
        return f.read()


# ---- kept -----------------------------------------------------------------------------------
# With 60 files a look reads 8 of them, others each time: before, need said 2
# and 0 in turn.
def until_seen(w, *cmd):
    for _ in range(200):
        out = w.run(None, *cmd)
        if "just read on" in out:
            return out
    bad("%s: the damaged copy was never read" % os.path.basename(w.w))
    return ""


for how, cmd in (("need", ("need",)), ("tree", ("tree",)), ("search", ("search", "d5"))):
    w = World("kept-" + how, {"d%d" % i: "document number %d" % i for i in range(1, 61)})
    w.run(0, "backup", "One")
    w.flip("One", "d5")
    quiet = digest(w.db)
    said = until_seen(w, *cmd)
    if "it is not counted" not in said or "could not be kept" in said:
        bad("kept: %s: %s" % (how, said))
    if digest(w.db) == quiet:
        bad("kept: %s found it and did not write it down" % how)
    w.run(2, "need")
    now = digest(w.db)
    for _ in range(12):
        w.run(2, "need", has="1 of 60 files", lacks="just read")
    w.run(2, "at-risk", has="d5")
    w.run(2, "pending", has="d5")
    w.run(0, "status", has=["1 copy missing or damaged when last looked at", "others may be too. Check every copy"], lacks="up to date:    60 files")
    w.run(2, "restore-plan", has="1 with no good copy left")
    if digest(w.db) != now:
        bad("kept: a command that found nothing new wrote to the database")

w = World("kept-in-use", {"d%d" % i: "document number %d" % i for i in range(1, 61)})
w.run(0, "backup", "One")
w.flip("One", "d5")
# Another BRODALF takes it while the command runs: its lock is held here,
# which a command that only looks does not ask for.
with open(w.db + ".lock", "a+") as lock:
    fcntl.flock(lock, fcntl.LOCK_EX)
    t = time.time()
    said = until_seen(w, "need")
    if "could not be kept: another BRODALF is using the database" not in said or "brodalf-cli check" not in said:
        bad("kept: in use: " + said)
    if "no longer count" in said or w.code != 2:
        bad("kept: in use: exit %d: %s" % (w.code, said))
os.unlink(w.db + ".lock")
until_seen(w, "need")
w.run(2, "need", lacks="just read")

if os.geteuid() != 0:
    w = World("kept-read-only", {"d%d" % i: "document number %d" % i for i in range(1, 61)})
    w.run(0, "backup", "One")
    w.flip("One", "d5")
    os.chmod(w.db, 0o444)
    os.chmod(w.w, 0o555)
    said = until_seen(w, "need")
    os.chmod(w.w, 0o755)
    os.chmod(w.db, 0o644)
    if "could not be kept" not in said:
        bad("kept: read-only: " + said)

# An encrypted database is written with its key too.
w = World("kept-sealed", {"d%d" % i: "document number %d" % i for i in range(1, 61)})
w.run(0, "passphrase", env=PASS)
w.run(0, "encrypt-catalog", "on", env=PASS)
w.env.update(PASS)
w.run(0, "backup", "One")
w.flip("One", "d5")
until_seen(w, "need")
w.run(2, "need", lacks="just read")

# ---- deleted --------------------------------------------------------------------------------
w = World("deleted", {"d1": "doc1", "d2": "doc2", "d3": "doc3"})
w.run(0, "backup", "One")
w.write("thesis", "never backed up")
shutil.copy(os.path.join(w.docs, "d3"), os.path.join(w.docs, "letter"))
w.run(0, "scan")
w.flip("One", "d2")
w.run(2, "check", "One")
w.remove("d1", "d2", "thesis", "letter")
w.run(0, "scan")
w.run(0, "deleted", has=["d1 (4 bytes), last seen", "no good copy left", "on no drive (it was never backed up)",
                         "One has the same contents, as Docs/d3"])
rows = {r["path"]: r for r in w.json(0, "deleted")}
got = {p: (r["backed_up"], r["restorable"], r["no_good_copy_left"], r.get("same_contents_as")) for p, r in rows.items()}
if got != {"d1": (True, True, False, None), "d2": (False, False, True, None), "thesis": (False, False, False, None),
           "letter": (False, True, False, "Docs/d3")}:
    bad("deleted: JSON: %r" % got)
w.run(2, "restore-plan", "--deleted", has=["4 files to restore, 1 with no copy anywhere, 1 with no good copy left"])
out = os.path.join(w.w, "out")
w.run(2, "restore", out, "--deleted", has=["2 restored", "1 never backed up", "1 with no good copy left", "thesis was never backed up",
                                           "d2: every copy of it was found damaged"])
if sorted(os.listdir(out)) != ["d1", "letter"]:
    bad("deleted: restored %r" % os.listdir(out))
w.run(2, "restore", out, "--deleted", "--path", "Docs/thesis", has="thesis was never backed up", lacks="no deleted file")
w.run(0, "restore", out, "--deleted", "--path", "Docs/letter", has="1 already there")
w.run(0, "search", "letter", has="its contents are those of Docs/d3, on One")
w.run(0, "search", "d2", has="(no good copy left)")
j = w.json(2, "restore", out, "--deleted")
if (j.get("files_no_copy"), j.get("files_no_good_copy")) != (2, 1):
    bad("deleted: restore --json: %r" % j)

# ---- plans ----------------------------------------------------------------------------------
w = World("plans", {"d1": "doc1", "d2": "doc2", "secret/s": "s"})
w.env.update(PASS)
w.run(0, "encrypt-folder", "Docs", "secret")
w.run(0, "backup", "One")
time.sleep(1.1)
now = time.strftime("%Y-%m-%d %H:%M:%S")
for k in PASS:
    del w.env[k]
w.run(2, "restore", os.path.join(w.w, "o1"), "--before", now, has="every other file is as the scan", lacks="\nevery file is")
w.run(2, "restore-plan", "--before", now, has="every other file comes back as", lacks="\nevery file comes")
w.run(2, "restore-plan", has="[1 of them needs the passphrase]")
w.run(0, "restore-plan", "--before", now, has="every file comes back as", env=PASS)
w.run(0, "restore", os.path.join(w.w, "o2"), "--before", now, has="every file is as the scan", env=PASS)
w.run(2, "restore", os.path.join(w.w, "o3"), "--before", "2020-01-01", has="nothing to restore")
w.run(2, "restore-plan", "--before", "2020-01-01", has="nothing to restore")
w.run(0, "restore", os.path.join(w.w, "o3"), "--deleted", has="nothing to restore")
# A file stands where a folder must go: left alone, so not every file is as it was.
os.makedirs(os.path.join(w.w, "o4"))
with open(os.path.join(w.w, "o4", "secret"), "w") as f:
    f.write("in the way")
w.run(2, "restore-plan", "--dest", os.path.join(w.w, "o4"), has="would be left alone", env=PASS)
w.run(2, "restore", os.path.join(w.w, "o4"), "--before", now, "--keep-both", has="every other file is", lacks="\nevery file is", env=PASS)
w.run(0, "drive-lost", "One", "lost", "--yes")
w.unplug("One")
w.run(2, "restore", os.path.join(w.w, "o5"), "--before", now, has="only on One, marked lost", lacks="found it", env=PASS)
w.run(2, "restore-plan", "--before", now, has="only on One, marked lost", lacks=["found it", "these cannot come back"], env=PASS)
w.run(2, "restore-plan", env=PASS)

w = World("empty", {"a": "a"})
# A folder that was empty then: nothing to restore, and nothing amiss.
os.makedirs(os.path.join(w.pc, "Empty"))
w.run(0, "add", os.path.join(w.pc, "Empty"))
w.run(0, "scan")
time.sleep(1.1)
then = time.strftime("%Y-%m-%d %H:%M:%S")
w.run(0, "restore", os.path.join(w.w, "o3"), "--root", "Empty", "--before", then, has="nothing to restore")
w.run(0, "restore-plan", "--root", "Empty", "--before", then, has="nothing to restore")

# ---- places ---------------------------------------------------------------------------------
w = World("places", {"s": "starred", "t": "plain"}, drives=("One", "Two"))
w.run(0, "star", "Docs", "s")
os.makedirs(os.path.join(w.plug, "Cloud"))
w.run(0, "place", os.path.join(w.plug, "Cloud"), "Dropbox on laptop")
for d in ("One", "Two", "Dropbox on laptop"):
    w.run(None, "backup", d)
w.run(0, "drive-lost", "Two", "broken", "--yes")


def counts():
    s = {r["path"]: r for r in w.json(0, "search", "*") if not r["folder"]}["s"]
    st = {r["drive"]: r for r in w.json(0, "status")}
    v = {r["drive"]: r["counts"] for r in w.json(0, "versions", "Docs", "s")}
    return s, st, v


s, st, v = counts()
if "Dropbox on laptop" not in s["drives_not_counting"] or "One" in s["drives_not_counting"] or ("Two" in s["drives"]) != ("Two" in s["drives_not_counting"]):
    bad("places: search --json: %r" % s)
if [st[d]["counts"] for d in ("One", "Two", "Dropbox on laptop")] != [True, False, False] or v != {"One": True, "Two": False, "Dropbox on laptop": False}:
    bad("places: status %r, versions %r" % ({k: r["counts"] for k, r in st.items()}, v))
if st["Dropbox on laptop"]["files_held"] != 1 or st["Dropbox on laptop"]["files_current"]:
    bad("places: status of the place: %r" % st["Dropbox on laptop"])
w.run(0, "search", "s", has="Dropbox on laptop (extra place, does not count)")
w.run(0, "drive-lost", "One", "lost", "--yes")
# Every file is there and restores from the lost drives plugged in, and none is backed up.
w.run(0, "tree", has="2 of 2 available, 2 on no drive that counts", lacks="not backed up")
w.remove("s")
w.run(2, "scan")
d = [r for r in w.json(0, "deleted") if r["path"] == "s"][0]
if sorted(d["drives_not_counting"]) != sorted(d["drives"]) or d["backed_up"]:
    bad("places: deleted --json: %r" % d)

# ---- damaged --------------------------------------------------------------------------------
w = World("damaged", {"d1": "doc1", "d2": "doc2"}, target=2, drives=("One", "Two"))
w.run(0, "backup", "One", "Two")
w.unplug("Two")
os.remove(w.copy("One", "d1"))
w.run(2, "check", "One")
for cmd in (("tree",), ("search", "d1")):
    w.run(0, *cmd, has="on One; a good one is on Two: plug it in")
w.write("d1", "doc1, changed since")
w.run(0, "scan")
os.rename(os.path.join(w.off, "Two"), os.path.join(w.plug, "Two"))
w.run(None, "backup", "One", "Two")
w.unplug("Two")
os.remove(w.copy("One", "d1"))
w.run(None, "check", "One")
said, j = w.run(0, "search", "d1"), w.json(0, "search", "d1")[0]
if "[%s]" % j["state"] not in said or j["drives"] != ["Two"] or "Two" not in said:
    bad("damaged: search says %s\nand as JSON %r" % (said, j))

# ---- texts ----------------------------------------------------------------------------------
w = World("texts", {"big%d" % i: "x" * 300000 + str(i) for i in range(2)}, drives=("Two", "One"))
w.run(0, "backup", "Two")
w.env["BRODALF_TEST_SPACE"] = ";".join("%s/%s=%d" % (w.plug, n, 1100000 if n == "One" else 100000000) for n in NAMES)
for cmd in (("preview", "One"), ("backup", "One")):
    w.run(0, *cmd, has="nothing waits", lacks=["wait for another drive", "waits for another drive;"])
w.write("small", "s")
w.write("big3", "x" * 400000)
w.run(0, "scan")
w.run(None, "pending", "One", lacks="none of the 1 file")

w = World("ages", {"a": "a"})
for hours, words in ((5, "5 hours ago"), (47, "47 hours ago"), (336, "14 days ago"), (24 * 100, "3 months ago"), (8760 * 5 + 48, "5 years ago")):
    w.run(2, "need", has=words + ": files changed since", env={"LD_PRELOAD": CLOCK, "BRODALF_TEST_AHEAD": str(hours * 3600 + 60)})
w.run(None, "preview", "One", has="that scan is 14 days old", env={"LD_PRELOAD": CLOCK, "BRODALF_TEST_AHEAD": str(336 * 3600 + 60)})

if os.geteuid() != 0:
    w = World("unread", {"a": "a", "b": "b"})
    w.write("c", "c")
    os.chmod(os.path.join(w.docs, "c"), 0)
    w.run(2, "scan")
    w.run(0, "status", "One", has="not on it:     3 files")
    os.chmod(os.path.join(w.docs, "c"), 0o600)

print("\n%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
