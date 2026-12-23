#!/usr/bin/env python3
"""What the command line says of files, in words and as JSON.

kinds    every kind of file there can be (made by r2_g3_says), all drives
         away: tree, search, at-risk and export say "backed up" in no way of
         a file whose contents no drive that counts holds; and the window's
         words for each state (gui/main.c, and in German) do not either.
edited   an edited file with its drives away, and with an extra place.
same     a file whose contents another file's copy has.
broken   restore and its plan read a drive marked broken last.
aside    a damaged copy of a newer version is moved aside too.
unread   a file no scan could read is in the plan and in versions.
before   a file deleted since, whose contents another file's copy holds.
small    a file to be encrypted now; at-risk's heading; a full disk.

Run as  r2_g3_cli.py <brodalf-cli-hw> <r2_g3_says> <libfail_io.so> <source folder> <empty work folder>  (POSIX only).
"""
import csv
import json
import os
import re
import shutil
import subprocess
import sys
import time

CLI, SAYS, FAIL_IO, SRC, WORK = map(os.path.abspath, sys.argv[1:6])
failures = []
shutil.rmtree(WORK, ignore_errors=True)
STATE = os.path.join(WORK, "state")
os.makedirs(STATE)
BASE = {k: v for k, v in os.environ.items() if k not in ("BRODALF_RECOVERY_KEY", "LD_PRELOAD")}
BASE.update(BRODALF_LOG=os.path.join(STATE, "brodalf.log"), BRODALF_STATE=STATE, XDG_STATE_HOME=STATE, TMPDIR=STATE, HOME=STATE,
            BRODALF_PASSPHRASE="longenough1", BRODALF_NEW_PASSPHRASE="longenough1")
DRIVES = ("Red", "Blue", "Grey")


def bad(what):
    failures.append(what)
    print("FAIL:", what[:3000])


class World:
    """A folder of files, made-up drives (each a disk of its own) and a database."""

    def __init__(self, name, files, target=2, drives=("Red", "Blue")):
        self.w = os.path.join(WORK, name)
        self.root, self.mnt = os.path.join(self.w, "PC", "T"), os.path.join(self.w, "mnt")
        os.makedirs(self.mnt)
        for rel, text in files.items():
            self.write(rel, text)
        pc = os.path.join(self.w, "PC")
        hw, vol = ["%s=PC disk|S6Z1NJ0W1234|500000000000|aaaa-0001|0|d0" % pc], [pc]
        for i, d in enumerate(DRIVES + ("Cloud",)):
            p = os.path.join(self.mnt, d)
            hw.append("%s=WD %s|WX-%d%d%d%d%d%d|100000000|v%d|%d|id%d" % (p, d, i, i, i, i, i, i, i, i + 1, i))
            vol.append(p)
        self.env = dict(BASE, BRODALF_TEST_HW=";".join(hw), BRODALF_TEST_SPACE=";".join("%s=100000000" % v for v in vol[1:]),
                        BRODALF_TEST_VOLUMES=";".join(vol), BRODALF_TEST_MOUNTS=self.mnt)
        self.db = os.path.join(pc, "f.brodalf")
        self.ok("new", self.root)
        self.ok("option", "reserve_mb", "1")
        self.ok("target", str(target))
        self.ok("scan")
        for d in drives:
            os.makedirs(os.path.join(self.mnt, d))
            self.ok("drive", os.path.join(self.mnt, d), d)

    def write(self, rel, text):
        p = os.path.join(self.root, rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(text)

    def run(self, *a, **env):
        r = subprocess.run([CLI, a[0], self.db, *a[1:]], env=dict(self.env, **env), cwd=self.w, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=300)
        return r.returncode, r.stdout

    def ok(self, *a, **env):
        rc, o = self.run(*a, **env)
        if rc:
            bad("%s: exit %d\n%s" % (" ".join(a), rc, o))
        return o

    def says(self, what, *a, has=(), lacks=(), code=None, **env):
        rc, o = self.run(*a, **env)
        if code is not None and rc != code:
            bad("%s: exit %d, not %d\n%s" % (what, rc, code, o))
        for t in has:
            if t not in o:
                bad("%s: lacks %r\n%s" % (what, t, o))
        for t in lacks:
            if t in o:
                bad("%s: has %r\n%s" % (what, t, o))
        return o

    def json(self, *a, **env):
        o = self.run(*a, "--json", **env)[1]
        try:
            return json.loads(o[min(i for i in (o.find("["), o.find("{")) if i >= 0):])
        except ValueError:
            bad("%s: no JSON\n%s" % (a, o))
            return {}

    def away(self, *drives):
        os.makedirs(os.path.join(self.w, "away"), exist_ok=True)
        for d in drives:
            os.rename(os.path.join(self.mnt, d), os.path.join(self.w, "away", d))

    def back(self, *drives):
        for d in drives:
            os.rename(os.path.join(self.w, "away", d), os.path.join(self.mnt, d))

    def copies(self, d):
        """The copies on a drive: path under its folder for this database -> full path."""
        r = {}
        for dp, _, fn in os.walk(os.path.join(self.mnt, d, "BRODALF")):
            for f in fn:
                p = os.path.join(dp, f)
                rel = os.path.relpath(p, os.path.join(self.mnt, d, "BRODALF")).split(os.sep, 1)
                if len(rel) == 2 and len(rel[0]) == 36:
                    r[rel[1]] = p
        return r


def tree_file(tree, name):
    for n in tree:
        if n.get("name") == name and not n.get("folder"):
            return n
        x = tree_file(n.get("children", []), name)
        if x:
            return x
    return None


# ---- kinds: "safe" and "bare" are in the names (tests/r2_g3_says.c) ------------------------------
base = os.path.join(WORK, "kinds")
os.makedirs(base)
subprocess.run([SAYS, base], env=BASE, stdout=subprocess.DEVNULL, check=True)
os.makedirs(os.path.join(WORK, "kinds-away"))
for d in os.listdir(base):
    if d.endswith((" here", " away")):
        os.rename(os.path.join(base, d), os.path.join(WORK, "kinds-away", d))
db = os.path.join(base, "says.brodalf")


def ask(*a):
    r = subprocess.run([CLI, a[0], db, *a[1:]], env=BASE, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=300)
    return r.stdout


# Words that say or let it seem that a file is backed up as it is now.
CLAIMS = re.compile(r"\[(available|offline)\b|(?<!not )(?<!never )(?<!no longer )backed up", re.I)
n = {"safe": 0, "bare": 0}
for view, line in [("tree", l) for l in ask("tree").splitlines()] + [("search", l) for l in ask("search", "bare safe").splitlines()] + \
                  [("search", l) for l in ask("search", "0").splitlines()]:
    m = re.search(r"\b(safe|bare)\d{5}\b", line)
    if not m or "deleted" in line:
        continue
    n[m.group(1)] += 1
    said = line[m.end():].strip()
    if m.group(1) == "bare" and (not said or CLAIMS.search(said)):
        bad("%s: a file no drive that counts holds: %r" % (view, line))
    if m.group(1) == "safe" and not (CLAIMS.search(said) or "damaged" in said or "older version available" in said):
        bad("%s: a file that is backed up: %r" % (view, line))
if n["safe"] < 100 or n["bare"] < 1000:
    bad("kinds: the tree and the search have %r files" % n)


def walk(nodes):
    for x in nodes:
        yield x
        yield from walk(x.get("children", []))


for view, nodes in (("tree", walk(json.loads(ask("tree", "--json")))), ("search", json.loads(ask("search", "0", "--json")))):
    for x in nodes:
        name = os.path.basename(x.get("path") or x.get("name", ""))
        if name.startswith("bare") and x["state"] in ("available", "offline"):
            bad("%s --json: %r" % (view, x))
risk = ask("at-risk", "--all")
live = {m for m in re.findall(r"\b(?:safe|bare)\d{5}\b", "\n".join(l for l in ask("tree").splitlines() if "deleted" not in l))}
listed = set(re.findall(r"\b(?:safe|bare)\d{5}\b", risk))
if listed != {x for x in live if x.startswith("bare")}:
    bad("at-risk lists others than the files no drive that counts holds: %s" % sorted(listed ^ {x for x in live if x.startswith("bare")})[:9])
ask("export", os.path.join(WORK, "x.csv"))
with open(os.path.join(WORK, "x.csv"), encoding="utf-8-sig", newline="") as f:
    for row in csv.DictReader(f):
        good = [d for d in re.split(r"[;,]\s*", row["Drives with the file as it is now"]) if d.startswith("Good") and "(" not in d]
        if "bare" in row["File"] and good and "deleted" not in " ".join(row.values()).lower():
            bad("export: %r" % row)

# The window: one table of words, a row for each state.
with open(os.path.join(SRC, "gui", "main.c"), encoding="utf-8") as f:
    main = f.read()
with open(os.path.join(SRC, "include", "brodalf.h"), encoding="utf-8") as f:
    states = re.findall(r"\bBD_STATE_\w+(?=[ ,\n/=])", re.search(r"typedef enum \{\s*BD_STATE_AVAILABLE.*?BD_STATE_COUNT", f.read(), re.S).group(0))
sys.path.insert(0, os.path.join(SRC, "tools"))
import lang  # noqa: E402
DE = {e.msgid: e.msgstr.get(0, "") for e in lang.read_po(os.path.join(SRC, "gui", "lang", "de.po")) if not e.obsolete}
table = main[main.index("SAYS[BD_STATE_COUNT] = {") + len("SAYS[BD_STATE_COUNT] = {"):]
table = table[:table.index("\n    };")]
rows = {m.group(1): m.group(2) for m in re.finditer(r"\[(BD_STATE_\w+)\] = \{(.*?)\n?\s*TONE_\w+, \d\}", table, re.S)}
for s in dict.fromkeys(states):
    if s == "BD_STATE_COUNT":
        continue
    if s not in rows:
        bad("window: no words for %s" % s)
        continue
    for t in re.findall(r'N_\(L"([^"]*)"\)', rows[s]):
        for words, claim in ((t, r"(?<!not )(?<!Not )\b[Bb]acked up\b"), (DE.get(t, ""), r"(?<![Nn]icht )\b[Gg]esichert\b")):
            if re.search(claim, words) and s not in ("BD_STATE_AVAILABLE", "BD_STATE_OFFLINE"):
                bad("window: %s says %r" % (s, words))
if re.search(r"case BD_STATE_\w+: *(\*tone|return T\()", main):
    bad("window: words for a state outside its table")

# ---- edited --------------------------------------------------------------------------------------
w = World("edited", {"letter.txt": "v1", "o.txt": "o"})
w.ok("backup", "Red", "Blue")
w.away("Red", "Blue")
w.write("letter.txt", "a week of work")
w.ok("scan")
w.says("edited: tree", "tree", has=["letter.txt  v2  [changed since backup: only an older version has a copy, on Blue, Red",
                                    "o.txt  [offline: plug in ", "0 of 2 available, 1 not backed up"])
w.says("edited: search", "search", "letter", has=["[changed since backup]  only an older version has a copy, on Blue; Red"], lacks=["offline"])
j = w.json("search", "letter")[0]
if (j["state"], j["drives"], j.get("older_version_on")) != ("changed since backup", [], "Blue; Red"):
    bad("edited: search --json %r" % j)
w = World("place", {"s.txt": "v1", "o.txt": "o"}, target=1, drives=("Red",))
os.makedirs(os.path.join(w.mnt, "Cloud"))
w.ok("place", os.path.join(w.mnt, "Cloud"), "Dropbox folder")
w.ok("star", "T/s.txt")
w.ok("backup", "Dropbox folder")
w.says("place: tree", "tree", has=["s.txt  [only in an extra place, no drive has it]"])
w.says("place: versions", "versions", "T/s.txt", has=["on Dropbox folder (ok, connected", "extra place: does not count"])
if not all(v["extra_place"] for v in w.json("versions", "T/s.txt")):
    bad("place: versions --json")
w.write("s.txt", "v2, longer")
w.ok("scan")
w.says("place, edited: tree", "tree", has=["s.txt  v2  [changed since backup: only an older version has a copy, on Dropbox folder"], lacks=["only in an extra place"])

# ---- same ----------------------------------------------------------------------------------------
w = World("same", {"plan.txt": "the plan", "budget.txt": "the budget"})
w.ok("backup", "Red", "Blue")
w.write("plan.txt", "the budget")
w.ok("scan")
w.says("same: tree", "tree", has=["plan.txt  v2  [no copy of its own: its contents are those of T/budget.txt, on Blue, Red"], lacks=["offline"])
w.says("same: search", "search", "plan", has=["[no copy of its own]  its contents are those of T/budget.txt, on Blue, Red"])
if tree_file(w.json("tree"), "plan.txt")["same_contents_as"] != "T/budget.txt":
    bad("same: tree --json")
w.says("same: versions", "versions", "T/plan.txt", has=["restore gives them from there"], lacks=["what restore gives now"])
if [v["version"] for v in w.json("versions", "T/plan.txt") if v["restore_gives"]] != [2]:
    bad("same: versions --json does not say that a restore gives version 2")
w.ok("drive-lost", "Red", "broken", "--yes")
w.says("same, a drive marked broken: tree", "tree", has=["plan.txt  v2  [no copy of its own"], lacks=["marked broken"])
p = w.json("restore-plan")
if p["files_older_version"] or [d["drive"] for d in p["drives"]] != ["Blue"]:
    bad("same: the plan counts an older version: %r" % p)

w = World("same-older", {"a.txt": "alike", "b.txt": "alike too"}, target=1, drives=("Red",))
w.write("b.txt", "alike")
w.ok("scan")
w.write("b.txt", "only here")
w.write("c.txt", "never copied")
os.rename(os.path.join(w.root, "b.txt"), os.path.join(w.w, "b.txt"))
w.run("backup", "Red") # b.txt is not there just then
os.rename(os.path.join(w.w, "b.txt"), os.path.join(w.root, "b.txt"))
w.ok("scan")
gives = {f: [v["version"] for v in w.json("versions", "T/" + f) if v["restore_gives"]] for f in ("a.txt", "b.txt", "c.txt")}
# What another file's copy holds stands for what a file holds now, never for an older version of it.
if gives != {"a.txt": [1], "b.txt": [], "c.txt": []} or w.json("restore-plan")["files_no_copy"] != 2:
    bad("same, an older version: versions says a restore gives %r, the plan %r" % (gives, w.json("restore-plan")))

# ---- broken --------------------------------------------------------------------------------------
w = World("broken", {"f%d.txt" % i: "file %d" % i for i in range(5)})
w.ok("backup", "Red", "Blue")
w.says("whole: plan", "restore-plan", has=["1. Red: 5 files"])
w.ok("drive-lost", "Red", "broken", "--yes")
w.says("broken: plan", "restore-plan", has=["1. Blue: 5 files"], lacks=["Red: "])
for p in w.copies("Red").values(): # a copy read from Red would be found damaged
    if p.endswith(".txt") and "/T/" in p:
        os.chmod(p, 0o644)
        st = os.stat(p)
        with open(p, "r+") as f:
            f.write("FILE")
        os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
w.says("broken: restore", "restore", os.path.join(w.w, "out"), code=0, has=["restore: 5 restored"], lacks=["damaged"])
w.away("Blue")
w.says("broken, the other away: plan", "restore-plan", has=["1. Blue: 5 files"])
w.says("only the broken one", "restore-plan", has=["[marked broken: only for what no other drive holds]"], lacks=["1. Blue"]) if not w.ok("drive-lost", "Blue", "lost", "--yes") else None

# ---- aside ---------------------------------------------------------------------------------------
w = World("aside", {"a.txt": "v1", "b.txt": "b"}, target=1, drives=("Red",))
w.ok("backup", "Red")
w.write("a.txt", "second")
w.ok("backup", "Red", "--scan")
p = w.copies("Red")[".versions/T/a.v2.txt"]
os.chmod(p, 0o644)
with open(p, "w") as f:
    f.write("XXXXXX")
w.says("aside: check", "check", "Red", code=2, has=["damaged on drive: .versions/T/a.v2.txt"])
w.says("aside: backup", "backup", "Red", has=["1 damaged copy repaired"], lacks=["went alongside"])
c = {k: open(v).read() for k, v in w.copies("Red").items() if k.endswith(".txt") and "T/" in k}
if c.get(".versions/T/a.v2.txt") != "second" or c.get(".versions/T/a.damaged.txt") != "XXXXXX" or c.get("T/a.txt") != "v1" or len(c) != 4:
    bad("aside: on the drive now %r" % c)
w.says("aside: check again", "check", "Red", code=0)

# ---- unread --------------------------------------------------------------------------------------
w = World("unread", {"a.txt": "a"}, target=1, drives=("Red",))
w.write("mail.lck", "mail")
w.says("unread: scan", "scan", code=2, has=["cannot read mail.lck"], BRODALF_TEST_UNREADABLE=".lck")
w.says("unread: backup", "backup", "Red", code=2, has=["1 copied"])
w.says("unread: plan", "restore-plan", has=["2 files to restore, 1 with no copy anywhere"])
w.says("unread: versions", "versions", "T/mail.lck", has=["no scan has read this file yet", "no version and no copy"])

# ---- before: deleted before it had a copy, but another file has the same contents ------------------
w = World("before", {"a.txt": "never copied", "m.txt": "moved away", "k.txt": "k"}, target=1, drives=("Red",))
os.makedirs(os.path.join(w.w, "PC", "U"))
w.ok("add", os.path.join(w.w, "PC", "U"))
time.sleep(1.1)
then = time.strftime("%Y-%m-%d %H:%M:%S")
time.sleep(1.1)
os.remove(os.path.join(w.root, "a.txt"))
os.rename(os.path.join(w.root, "m.txt"), os.path.join(w.w, "PC", "U", "n.txt"))
w.ok("backup", "Red", "--scan")
w.says("before: plan", "restore-plan", "--before", then, has=["1. Red: 2 files"])
w.says("before: restore", "restore", os.path.join(w.w, "out"), "--before", then, code=2,
       has=["restore: 2 restored", "a.txt was not backed up while it was as it was then", "1 never backed up as they were then"])
if sorted(f for _, _, fn in os.walk(os.path.join(w.w, "out")) for f in fn) != ["k.txt", "m.txt"]:
    bad("before: restored others than k.txt and m.txt")

# ---- small ---------------------------------------------------------------------------------------
w = World("small", {"a.txt": "a", "Taxes/t.txt": "t"}, target=1, drives=("Red",))
w.ok("backup", "Red")
w.ok("encrypt-folder", "T", "Taxes")
os.rename(os.path.join(w.root, "a.txt"), os.path.join(w.root, "Taxes", "a.txt"))
w.ok("scan")
w.says("to encrypt: preview", "preview", "Red", has=["0 changed since their copy here, 1 whose copy here is not encrypted"],
       lacks=["go alongside their older copies"])
j = w.json("preview", "Red")
j = j[0] if isinstance(j, list) else j
if (j["files_to_copy"], j["files_changed"], j["files_to_encrypt"]) != (1, 0, 1):
    bad("to encrypt: preview --json %r" % j)
w.write("big.bin", "x" * 3000)
w.ok("scan")
space = w.env["BRODALF_TEST_SPACE"].replace("Red=100000000", "Red=900")
w.says("no room: at-risk", "at-risk", has=["none of your drives has the room"], lacks=["back up to these next"], BRODALF_TEST_SPACE=space)
w.says("room: at-risk", "at-risk", has=["back up to these next:\n  Red"])

w = World("full", {"a.txt": "hello"}, target=1, drives=("Red",))
w.ok("backup", "Red")
full = {"LD_PRELOAD": FAIL_IO, "FULL_DIR": os.path.join(w.w, "PC"), "FULL_BYTES": "1",
        "BRODALF_TEST_SPACE": w.env["BRODALF_TEST_SPACE"] + ";%s=1" % os.path.join(w.w, "PC")}
w.says("full disk: status", "status", has=["up to date:    1 file"], **full)
w.says("full disk: restore", "restore", os.path.join(w.w, "out"), has=["restore: 1 restored"], lacks=["cannot open database"], **full)
if not os.path.isfile(os.path.join(w.w, "out", "a.txt")):
    bad("full disk: nothing restored")
w.says("a disk with no room for a name: status", "status", has=["up to date:    1 file"], LD_PRELOAD=FAIL_IO, FAIL_OPEN=".brodalf.lock")

print("%d failure(s)" % len(failures))
sys.exit(1 if failures else 0)
