#!/usr/bin/env python3
"""A file whose contents changed while its size and date stayed is backed up:
after its backup root moved, when an older version of it was here, and on a
disk that keeps no change times. And nothing is read that need not be.

Run as  r4_n2_unread.py <brodalf-cli-hw> <empty work folder>   (POSIX only)
"""
import json
import os
import shutil
import subprocess
import sys

CLI = os.path.abspath(sys.argv[1])
WORK = os.path.abspath(sys.argv[2])
VAULT, NOTES = 300000, 6
failures = []


def bad(what):
    failures.append(what)
    print("FAIL:", what)


def read(p):
    with open(p, "rb") as f:
        return f.read()


class Case:
    """A root Docs with a container and some notes, on two drives, backed up."""

    def __init__(self, name, vault="vault.hc", **env):
        self.name, self.dir = name, os.path.join(WORK, name)
        shutil.rmtree(self.dir, ignore_errors=True)
        for d in ("home", "tmp", "mnt/A", "mnt/B", "Old/Docs"):
            os.makedirs(self.at(d))
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF")}
        hw = ["%s=PC|S0|500000000000|V0|8:0|i0" % self.at(p) for p in ("Old", "New", "rest")]
        hw += ["%s=D%s|S%s|1000000000000|V%s|9:%d|i%s" % (self.at("mnt/" + d), d, d, d, i + 1, d) for i, d in enumerate("AB")]
        self.env.update(HOME=self.at("home"), TMPDIR=self.at("tmp"), BRODALF_LOG=self.at("log.txt"), BRODALF_STATE=self.at("home"),
                        BRODALF_TEST_HW=";".join(hw), BRODALF_TEST_VOLUMES=self.at("mnt/A") + ";" + self.at("mnt/B"), **env)
        self.db, self.docs, self.vault = self.at("db.brodalf"), self.at("Old/Docs"), vault
        self.write(vault, os.urandom(VAULT))
        for i in range(NOTES):
            self.write("n%d.txt" % i, b"note %d" % i)
        self.run("new", self.db, self.docs)
        self.run("option", self.db, "reserve_mb", "4")
        for d in "AB":
            self.run("drive", self.db, self.at("mnt/" + d), d)
        self.backup()

    def at(self, p):
        return os.path.join(self.dir, p)

    def write(self, name, data, when=1760000000):
        p = os.path.join(self.docs, name)
        with open(p, "wb") as f:
            f.write(data)
        os.utime(p, (when, when))

    def use_vault(self):
        self.write(self.vault, os.urandom(VAULT))

    def run(self, *args, ok=(0,)):
        r = subprocess.run([CLI] + list(args), env=self.env, cwd=self.dir, capture_output=True, text=True, timeout=120)
        if ok and r.returncode not in ok:
            bad("%s: %s ended with %d\n%s%s" % (self.name, " ".join(args), r.returncode, r.stdout, r.stderr))
        return r.stdout + r.stderr

    def backup(self):
        return self.run("backup", self.db, "A", "B", "--scan")

    def scan(self, what, read=None, changed=None):
        r = subprocess.run([CLI, "scan", self.db, "--json"], env=self.env, cwd=self.dir, capture_output=True, text=True, timeout=120)
        d = json.loads(r.stdout)
        d = d.get("scan", d)
        if read is not None and d["bytes_hashed"] != read:
            bad("%s: %s: %d bytes read, not %d" % (self.name, what, d["bytes_hashed"], read))
        if changed is not None and d["files_changed"] != changed:
            bad("%s: %s: %d changed, not %d" % (self.name, what, d["files_changed"], changed))
        return d

    def restored(self, what):
        """What a restore gives is what is here."""
        shutil.rmtree(self.at("rest"), ignore_errors=True)
        self.run("restore", self.db, self.at("rest"))
        if read(os.path.join(self.at("rest"), self.vault)) != read(os.path.join(self.docs, self.vault)):
            bad("%s: %s: the restore gives other contents than are here" % (self.name, what))


ALL = VAULT + 6 * NOTES
shutil.rmtree(WORK, ignore_errors=True)
os.makedirs(WORK)

# An ordinary scan reads nothing twice.
c = Case("plain")
c.scan("scanned again", read=0, changed=0)
c.use_vault()
c.scan("used", read=VAULT, changed=1)
c.scan("scanned again", read=0, changed=0)

# The root is moved: nothing is read again, but for what changed.
c = Case("moved")
os.rename(c.at("Old"), c.at("New"))
c.docs = c.at("New/Docs")
c.run("root-move", c.db, "Docs", c.docs)
c.scan("moved", read=0, changed=0)
os.rename(c.at("New"), c.at("Old"))
c.docs = c.at("Old/Docs")
c.use_vault()
c.run("root-move", c.db, "Docs", c.docs)
c.scan("moved back, used", read=VAULT, changed=1)
c.backup()
c.restored("moved")

# It is copied to another place: each file is read, once.
c = Case("copied")
c.use_vault()
shutil.copytree(c.at("Old"), c.at("New"))
os.rename(c.at("Old"), c.at("gone"))
c.docs = c.at("New/Docs")
c.run("root-move", c.db, "Docs", c.docs)
o = c.backup()
if "nothing new" in o:
    bad("copied: the backup says there is nothing new\n" + o)
c.scan("scanned again", read=0, changed=0)
c.restored("copied")

# Copied to a disk that keeps no change times: read once too, then only the
# container.
c = Case("to-fat")
c.write("n1.txt", b"NOTE 1")
shutil.copytree(c.at("Old"), c.at("New"))
os.rename(c.at("Old"), c.at("gone"))
c.docs = c.at("New/Docs")
c.run("root-move", c.db, "Docs", c.docs)
c.env.update(BRODALF_TEST_NO_CTIME="1", BRODALF_TEST_TURN="-1")
c.scan("copied to FAT", read=ALL, changed=1)
c.scan("scanned again", read=VAULT, changed=0)

# An older version is here, with the size and date of the last one: it stays
# so at every scan until it is brought up to date.
for name, env in (("older", {}), ("older-fat", {"BRODALF_TEST_NO_CTIME": "1", "BRODALF_TEST_TURN": "-1"})):
    c = Case(name, vault="vault.bin" if env else "vault.hc")
    c.env.update(env)
    shutil.copytree(c.docs, c.at("image"))
    if env:
        c.write(c.vault, os.urandom(VAULT), 1760009999) # seen by its date, there
        os.utime(os.path.join(c.at("image"), c.vault), (1760000001, 1760000001))
    else:
        c.use_vault()
    c.write("n1.txt", b"a longer note")
    last = read(os.path.join(c.docs, c.vault))
    c.backup()
    shutil.rmtree(c.docs)
    shutil.copytree(c.at("image"), c.docs)
    os.remove(c.db)
    c.run("recover", c.at("mnt/A"), c.db, ok=None)
    for i in range(2):
        d = c.scan("scan %d after the recovery" % (i + 1), changed=0)
        if d.get("files_older_here", 2) != 2:
            bad("%s: scan %d after the recovery: %r older here, not 2" % (name, i + 1, d.get("files_older_here")))
    # Given the last version's date, it is still the older one.
    os.utime(os.path.join(c.docs, c.vault), ns=(0, (1760009999 if env else 1760000000) * 10**9))
    o = c.run("scan", c.db, ok=None)
    o = c.run("catch-up", c.db, ok=None)
    if read(os.path.join(c.docs, c.vault)) != last:
        bad("%s: catch-up left the older version\n%s" % (name, o))
    c.scan("after catch-up", changed=0)
    c.scan("again", read=0, changed=0)
    c.backup()
    c.restored("caught up")

# Kept as it is here, and used since: the next scan counts it.
c = Case("kept")
shutil.copytree(c.docs, c.at("image"))
c.use_vault()
c.write("n1.txt", b"a longer note")
c.backup()
shutil.rmtree(c.docs)
shutil.copytree(c.at("image"), c.docs)
os.remove(c.db)
c.run("recover", c.at("mnt/A"), c.at("mnt/B"), c.db, ok=None)
c.use_vault()
c.run("catch-up", c.db, "--keep")
c.scan("after --keep", changed=2)
c.backup()
c.restored("kept")

# A disk with no change times: containers and virtual disks are read at each
# scan, whatever the case of their name; other files in turns (none here).
for vault in ("vault.hc", "Old PC.VHDX", "x.Img"):
    c = Case("fat-" + vault, vault=vault, BRODALF_TEST_NO_CTIME="1", BRODALF_TEST_TURN="-1")
    c.scan("scanned again", read=VAULT, changed=0)
    c.use_vault()
    c.scan("used", read=VAULT, changed=1)
    c.backup()
    c.restored("used")
c = Case("fat-other", vault="film.mp4", BRODALF_TEST_NO_CTIME="1", BRODALF_TEST_TURN="-1")
c.scan("scanned again", read=0, changed=0)

# A backup with nothing to copy says what is known, not more.
c = Case("words")
o = c.backup()
if "nothing new to back up: a copy of every file is on record there (brodalf-cli check reads the copies)" not in o or "it holds" in o:
    bad("words: a backup with nothing to copy says\n" + o)

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
