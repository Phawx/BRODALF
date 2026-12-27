#!/usr/bin/env python3
"""What every command that only looks says, kept: a net under a rewrite of
the queries behind them.

  golden.py <brodalf-cli-hw> <empty work folder> [--update] [name ...]

Makes some 25 small databases, each a state somebody can be in (all backed
up, short of copies, files that could not be read, a root away, a drive lost
or wiped, a clone, a mass change, encrypted, a full drive ...), runs every
listing command on each, as text and with --json, and compares exit code,
output and errors with tests/golden/expected/<name>.txt. A difference is
printed as a diff and fails the test.

Not every difference is a mistake: when a change of words or of an answer is
meant, run it with --update, read `git diff tests/golden/expected` line by
line, and commit it with the change. Names after the options make only
those databases.

Times, IDs and the work folder are replaced by fixed words before anything
is compared (see normal()); file contents, names, sizes and file times are
always the same. POSIX only; brodalf-cli-hw is the command line with
tests/hw_hook.c, which gives each folder a disk of its own.
"""
import concurrent.futures
import datetime
import difflib
import json
import os
import re
import shutil
import subprocess
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))
KEPT = os.path.join(HERE, "expected")
UPDATE = "--update" in sys.argv
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
if len(ARGS) < 2:
    sys.exit(__doc__)
CLI, WORK, ONLY = os.path.abspath(ARGS[0]), os.path.abspath(ARGS[1]), ARGS[2:]
TODAY = datetime.datetime.now(datetime.timezone.utc).date()
FILE_TIME = 1614600000  # 2021-03-01 12:00 UTC: every file made is this old
PASS = {"BRODALF_PASSPHRASE": "golden words only"}


# ---- what is left out of the comparison -------------------------------------------------------------

def day_word(m):
    try:
        d = datetime.date(int(m.group(1)), int(m.group(2)), int(m.group(3)))
    except ValueError:
        return m.group(0)
    n = (d - TODAY).days
    return m.group(0) if n < -3 or n > 4000 else "<today%s>" % ("" if abs(n) <= 1 else "%+d" % n)


def ms_word(m):
    now = time.time() * 1000
    return "<now>" if abs(int(m.group(0)) - now) < 2 * 86400000 else m.group(0)


def normal(text, base):
    """Times of today, IDs, the work folder, and sizes that hang on the disk
    or on how well the database packs, as fixed words."""
    text = text.replace(base, "<W>")
    text = re.sub(r"\b[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}\b", "<id>", text)
    text = re.sub(r"\b(20\d\d)-(\d\d)-(\d\d)(?:[ T]\d\d:\d\d(?::\d\d)?)?\b", day_word, text)
    text = re.sub(r"\b1[5-9]\d{11}\b", ms_word, text)
    text = re.sub(r'("(?:free|total|room|kept_free|reserve|database_copies|database_newest|brodalf_other|used|own)_bytes": |'
                  r'"bytes_per_second": )\d+', r"\1<size>", text)
    size = r"[\d.]+ (?:bytes?|[KMGT]B)"
    text = re.sub(size + " free( of " + size + ")?", "<size> free", text)
    text = re.sub("(free on the drive: )" + size, r"\1<size>", text)
    text = re.sub(size + "( for its own files)", r"<size>\1", text)
    # What is short or left follows how big the database's own copy is.
    text = re.sub(size + "( left is too little)", r"<size>\1", text)
    text = re.sub(r'("bytes_short": )[1-9]\d*', r"\1<size>", text)
    text = re.sub(r"(cop(?:y|ies) of the database \()" + size + "(; the newest )?(?:" + size + ")?",
                  lambda m: m.group(1) + "<size>" + (m.group(2) + "<size>" if m.group(2) else ""), text)
    text = re.sub(r"(uses:|of that:)( +)" + size, r"\1\2<size>", text)
    text = re.sub(r"\d+( more cop(?:y|ies) of the database fit)", r"<n>\1", text)
    text = re.sub(r"\b[a-z2-7]{24}\b", "<hidden name>", text)
    return re.sub(r"[\d.]+ [KMG]B a second", "<speed>", text)


def pretty(text):
    """JSON one value a line, in the order it was written, so a diff says
    which one changed; anything that is not JSON as it came."""
    try:
        return json.dumps(json.loads(text), indent=1, ensure_ascii=False) + "\n"
    except ValueError:
        return "NOT JSON: " + text if text else text


# ---- making a database ------------------------------------------------------------------------------

class Made:
    def __init__(self, name):
        self.name, self.base, self.log = name, os.path.join(WORK, name), []
        self.db, self.hw, self.space = os.path.join(self.base, "my.brodalf"), {}, {}
        self.extra, self.user, self.lists = {}, {}, []
        for d in ("state", "tmp", "home"):
            os.makedirs(os.path.join(self.base, d))
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_LOG=self.at("state/brodalf.log"), BRODALF_STATE=self.at("state"),
                        XDG_STATE_HOME=self.at("state"), TMPDIR=self.at("tmp"), HOME=self.at("home"), TZ="UTC",
                        LC_ALL="C.UTF-8")

    def at(self, rel):
        return os.path.join(self.base, rel)

    def run(self, *args, env=None):
        e = dict(self.env, **self.extra, **(env or {}))
        e["BRODALF_TEST_HW"] = ";".join("%s=%s" % kv for kv in self.hw.items())
        if self.space:
            e["BRODALF_TEST_SPACE"] = ";".join("%s=%d" % kv for kv in self.space.items())
        p = subprocess.run([CLI] + [str(a) for a in args], cwd=self.base, env=e, stdin=subprocess.DEVNULL,
                           capture_output=True, timeout=300, **self.user)
        return p.returncode, p.stdout.decode("utf-8", "replace"), p.stderr.decode("utf-8", "replace")

    def do(self, *args, ok=(0,), env=None):
        """One step on the way: its exit code has to be one of ok."""
        cmd = [args[0]] + ([self.db] if args[0] not in ("recover",) else []) + list(args[1:])
        rc, o, e = self.run(*cmd, env=env)
        if rc not in ok:
            raise RuntimeError("%s: %s: exit %d\n%s%s" % (self.name, " ".join(map(str, args)), rc, o, e))
        return o + e

    def write(self, rel, text, day=0):
        """A file, day days newer than the others."""
        p = self.at(rel)
        os.makedirs(os.path.dirname(p), exist_ok=True)
        with open(p, "w") as f:
            f.write(text)
        os.utime(p, (FILE_TIME + day * 86400, FILE_TIME + day * 86400))

    def disk(self, rel, tag=None, model="Disk"):
        tag = tag or os.path.basename(rel)
        self.hw[self.at(rel)] = "%s|S-%s|1000000000000|V-%s|%s" % (model, tag, tag, tag)

    def root(self, name, files):
        for rel, text in files.items():
            self.write(name + "/" + rel, text)
        self.disk(name)

    def drive(self, name, *options, env=None):
        os.makedirs(self.at(name))
        if self.at(name) not in self.hw:
            self.disk(name)
        self.space[self.at(name)] = 100 << 30  # the same on every computer
        self.do("drive", self.at(name), name, *options, env=env)

    def tick(self):
        """The clock of the database (milliseconds) moves on."""
        time.sleep(0.01)


DOCS = {"letter.txt": "Dear Ada\n" * 20, "budget.csv": "a,b,c\n" * 50, "work/plan.md": "# Plan\n" * 9,
        "work/notes.md": "note\n" * 30, "work/old/2019.md": "nineteen\n" * 12, "work/old/2020.md": "twenty\n" * 14}
PHOTOS = {"2020/beach.jpg": "sand" * 700, "2020/hills.jpg": "hill" * 900, "2021/snow.jpg": "snow" * 800,
          "2021/copy of snow.jpg": "snow" * 800, "cover.jpg": "cover" * 300}


def base_two(m, backup=("Red", "Blue"), drives=("Red", "Blue"), options=(), env=None):
    """Two roots, two drives, everything on both."""
    m.root("Docs", DOCS)
    m.root("Photos", PHOTOS)
    m.do("new", m.at("Docs"), m.at("Photos"))
    m.do("scan")
    for d in drives:
        m.drive(d, *options, env=env)
        m.tick()
    for d in backup:
        m.do("backup", d, env=env, ok=(0, 2))
        m.tick()


def edit(m, day=1):
    """An ordinary day: two files changed, one new, one folder new."""
    m.write("Docs/letter.txt", "Dear Bob, day %d\n" % day * 22, day)
    m.write("Docs/work/notes.md", "another note %d\n" % day * 31, day)
    m.write("Docs/new %d.txt" % day, "new\n" * day * 7, day)
    m.write("Photos/20%d/lake.jpg" % (21 + day), "lake" * (500 + day), day)


MAKERS = {}


def made(f):
    MAKERS[f.__name__.replace("_", "-")] = f
    return f


@made
def empty(m):
    """A database that was just made: nothing scanned, no drive."""
    m.root("Docs", DOCS)
    m.do("new", m.at("Docs"))


@made
def no_drive(m):
    m.root("Docs", DOCS)
    m.do("new", m.at("Docs"))
    m.do("scan")


@made
def fine(m):
    """All as wished: two versions of some files, every one on both drives."""
    base_two(m)
    edit(m)
    m.do("scan")
    m.do("backup", "Red")
    m.tick()
    m.do("backup", "Blue")
    m.do("drive-location", "Red", "desk drawer")
    m.do("check", "Red")
    m.lists += [("versions", "Docs", "letter.txt"), ("restore-plan", "--path", "Docs/work"), ("search", "note", "md")]


@made
def short(m):
    """Short of copies in every way: on one drive, an older version only, on none."""
    base_two(m)
    edit(m, 1)
    m.do("scan")
    m.do("backup", "Red")
    edit(m, 2)
    m.do("scan")
    m.do("target", "3")
    m.lists += [("versions", "Docs", "letter.txt"), ("at-risk", "--root", "Docs"), ("at-risk", "--root", "Docs", "--all")]


@made
def away(m):
    """Short of copies, and the drives are not plugged in."""
    base_two(m)
    edit(m, 1)
    m.do("scan")
    m.do("backup", "Red")
    edit(m, 2)
    m.do("scan")
    for d in ("Red", "Blue"):
        os.rename(m.at(d), m.at(d + " in the cupboard"))
        m.hw[m.at(d + " in the cupboard")] = m.hw.pop(m.at(d))
        m.space[m.at(d + " in the cupboard")] = m.space.pop(m.at(d))
    red = m.at("Red in the cupboard")
    m.lists += [("versions", "Docs", "letter.txt"), ("tree", "--drive", red), ("search", "e", "--drive", red),
                ("restore-plan", "--drive", red)]


@made
def unread_files(m):
    """Files no scan could read: one new, one changed since its backup."""
    base_two(m)
    m.write("Docs/locked.pst", "mail" * 40)
    m.write("Photos/raw.pst", "raw" * 40)
    m.do("scan")
    m.do("backup", "Red")
    m.write("Docs/locked.pst", "more mail" * 40, 3)
    m.write("Docs/never read.pst", "x" * 77)
    m.extra["BRODALF_TEST_UNREADABLE"] = ".pst"
    m.do("scan", ok=(0, 1, 2))
    m.lists += [("versions", "Docs", "locked.pst"), ("versions", "Docs", "never read.pst")]


@made
def unopened_folder(m):
    """A folder that was backed up, and a new one, that cannot be opened."""
    base_two(m)
    m.write("Docs/private/diary.txt", "today")
    if os.geteuid() == 0:
        m.user = {"user": 65534, "group": 65534, "extra_groups": []}
        subprocess.check_call(["chown", "-R", "65534:65534", m.base])
    shut = [m.at("Docs/private"), m.at("Docs/work/old")]
    for d in shut:
        os.chmod(d, 0)
    try:
        m.do("scan", ok=(0, 1, 2))
    finally:
        for d in shut:
            os.chmod(d, 0o755)


@made
def root_away(m):
    base_two(m)
    edit(m)
    m.do("scan")
    os.rename(m.at("Photos"), m.at("elsewhere"))
    m.do("scan", ok=(0, 1, 2))


@made
def root_waits(m):
    """A root on a disk that is often away, and one that was stopped."""
    base_two(m)
    m.root("Music", {"song.ogg": "la" * 500})
    m.do("add", m.at("Music"))
    m.do("scan")
    m.do("wait", "Photos", "on")
    os.rename(m.at("Photos"), m.at("elsewhere"))
    m.do("scan", ok=(0, 1, 2))
    m.do("root-stop", "Docs")


@made
def root_emptied(m):
    base_two(m)
    shutil.rmtree(m.at("Photos"))
    os.makedirs(m.at("Photos"))
    m.do("scan", ok=(0, 1, 2))


@made
def drive_lost(m):
    """Three drives, one lost, one broken: some versions only on those."""
    base_two(m, drives=("Red", "Blue", "Green"), backup=("Red",))
    edit(m, 1)
    m.do("scan")
    m.do("backup", "Blue")
    edit(m, 2)
    m.do("scan")
    m.do("backup", "Green")
    m.do("drive-lost", "Red", "lost", "--yes")
    m.do("drive-lost", "Blue", "broken", "--yes")
    os.rename(m.at("Blue"), m.at("broken one"))
    m.lists += [("versions", "Docs", "letter.txt")]


@made
def drive_wiped(m):
    base_two(m)
    shutil.rmtree(m.at("Red"))
    os.makedirs(m.at("Red"))
    m.do("status", ok=(0, 1, 2))


@made
def wiped_set_up_new(m):
    base_two(m)
    shutil.rmtree(m.at("Red"))
    os.makedirs(m.at("Red"))
    m.do("drive", m.at("Red"), "Red two", "--new")
    m.do("backup", "Red two")


@made
def clone(m):
    """A drive copied whole to another disk: the ID is there twice."""
    base_two(m)
    shutil.copytree(m.at("Red"), m.at("Red copy"), symlinks=True)
    os.rename(m.at("Red"), m.at("put away"))
    m.disk("Red copy")
    m.write("Docs/later.txt", "later")
    m.do("scan")
    m.do("backup", m.at("Red copy"), ok=(0, 1, 2))


@made
def mass_change(m):
    """Every photo rewritten, as ransomware does; a backup is held."""
    m.root("Docs", DOCS)
    m.root("Photos", {"%d/p%03d.jpg" % (2010 + i % 5, i): "picture %d " % i * 40 for i in range(60)})
    m.do("new", m.at("Docs"), m.at("Photos"))
    m.do("scan")
    for d in ("Red", "Blue"):
        m.drive(d)
        m.do("backup", d)
    for i in range(60):
        if i % 8:
            m.write("Photos/%d/p%03d.jpg" % (2010 + i % 5, i), "scrambled %d " % i * 40, 2)
        else:
            os.remove(m.at("Photos/%d/p%03d.jpg" % (2010 + i % 5, i)))
    m.do("scan")
    m.do("backup", "Red", ok=(5,))
    m.lists += [("restore-plan", "--changed")]


@made
def encrypted(m):
    """A drive with hidden names, an encrypted one, a plain one with an
    encrypted folder; listed without the passphrase, which none needs."""
    m.root("Docs", DOCS)
    m.root("Photos", PHOTOS)
    m.do("new", m.at("Docs"), m.at("Photos"))
    m.do("scan")
    m.do("passphrase", env={"BRODALF_NEW_PASSPHRASE": PASS["BRODALF_PASSPHRASE"]})
    m.do("encrypt-folder", "Docs", "work", env=PASS)
    m.drive("Red", "--encrypt", "--hide-names", env=PASS)
    m.drive("Blue", "--encrypt", env=PASS)
    m.drive("Plain")
    for d in ("Red", "Blue", "Plain"):
        m.do("backup", d, env=PASS)
        m.tick()
    edit(m)
    m.do("scan")
    m.do("backup", "Plain", ok=(0, 1, 2))
    m.lists += [("versions", "Docs", "work/notes.md")]


@made
def encrypted_database(m):
    m.extra.update(PASS)
    base_two(m, backup=("Red",))
    m.do("passphrase", env={"BRODALF_NEW_PASSPHRASE": PASS["BRODALF_PASSPHRASE"]})
    m.do("encrypt-database", "on")


@made
def starred(m):
    """Starred files, an extra place that has room for some of them, and a
    file only the place holds."""
    base_two(m, backup=("Red",))
    m.do("star", "Photos", "2020")
    m.do("star", "Docs", "letter.txt")
    os.makedirs(m.at("Dropbox"))
    m.disk("Dropbox", tag="cloud")
    m.do("place", m.at("Dropbox"), "Dropbox folder on the laptop", "--limit", "6KB")
    m.do("backup", m.at("Dropbox"), ok=(0, 1, 2))
    m.write("Docs/tax.txt", "tax" * 20, 1)
    m.do("star", "Docs")
    m.do("scan")
    m.do("place-limit", "Dropbox folder on the laptop", "none")
    m.do("backup", m.at("Dropbox"), ok=(0, 1, 2))
    m.write("Photos/2020/beach.jpg", "beach" * 700, 2)
    m.do("scan")
    m.lists += [("versions", "Docs", "tax.txt"), ("status", "Dropbox folder on the laptop")]


@made
def deleted_and_moved(m):
    """Files deleted (some seen, some left out by a rule), a folder renamed,
    a file whose name a folder took, a deleted file no drive holds."""
    base_two(m, backup=("Red",))
    m.write("Docs/short lived.txt", "gone before any backup")
    m.write("Docs/scratch/a.bak", "a")
    m.write("Docs/scratch/b.bak", "b")
    m.do("scan")
    m.do("backup", "Blue")
    m.write("Docs/very short lived.txt", "never on a drive")
    m.do("scan")
    os.remove(m.at("Docs/very short lived.txt"))
    os.remove(m.at("Docs/budget.csv"))
    shutil.rmtree(m.at("Photos/2020"))
    os.rename(m.at("Photos/2021"), m.at("Photos/winter"))
    os.rename(m.at("Docs/work/plan.md"), m.at("Docs/plan now.md"))
    os.remove(m.at("Docs/letter.txt"))
    m.write("Docs/letter.txt/inside.txt", "a folder now")
    m.do("skip", "--add", "*.bak")
    m.do("scan")
    m.do("deleted-ack", "Docs", "budget.csv")
    m.write("Docs/work/notes.md", "changed again\n" * 9, 4)
    m.do("scan")
    m.do("backup", "Red")
    m.lists += [("versions", "Docs", "budget.csv"), ("versions", "Docs", "plan now.md"), ("versions", "Docs", "work/plan.md"),
                ("restore-plan", "--deleted"), ("restore-plan", "--deleted", "--path", "Photos/2020"),
                ("deleted", "--root", "Photos")]


@made
def before(m):
    """Five days in the life of two folders, asked for at the times between."""
    base_two(m, backup=("Red",))
    marks = []
    for day in (1, 2):
        time.sleep(1.2)
        marks.append(datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%d %H:%M:%S"))
        time.sleep(1.2)
        edit(m, day)
        if day == 2:
            os.remove(m.at("Docs/budget.csv"))
        m.do("scan")
        m.do("backup", "Red" if day == 1 else "Blue")
    for t in marks + ["2100-01-01"]:
        m.lists += [("restore-plan", "--before", t)]
    m.lists += [("versions", "Docs", "letter.txt"), ("versions", "Docs", "budget.csv")]


@made
def full_drive(m):
    """A drive too small for the files, and one with no room at all."""
    m.root("Docs", DOCS)
    m.root("Films", {"film%02d.mkv" % i: "f" * (300000 + i) for i in range(12)})
    m.do("new", m.at("Docs"), m.at("Films"))
    m.do("option", "reserve_mb", "1")
    m.do("scan")
    m.drive("Red")
    m.drive("Tiny")
    m.space[m.at("Red")] = 1048576 + 2000000
    m.space[m.at("Tiny")] = 900000
    m.do("backup", "Red", ok=(1, 2, 3))
    m.do("backup", "Tiny", ok=(1, 2, 3))


@made
def same_disk(m):
    """A drive on the disk of one root, two drives on one disk, and one
    whose drive test waits to be read back."""
    m.disk("Red", tag="Docs")
    m.hw[m.at("Blue")] = "Disk|S-Green|1000000000000|V-Blue|Green"
    base_two(m, drives=("Red", "Blue", "Green", "Grey"), backup=())
    m.do("backup", "Red", "Blue", "Green", ok=(0, 1, 2))
    m.extra.update(BRODALF_TEST_FREE="200000")
    m.do("drive-test", "Grey", "write", "--yes", "--anyway", ok=(0, 1, 2))


@made
def damaged(m):
    """Copies a check found damaged or missing, and a file damaged on the PC."""
    m.extra["BRODALF_TEST_NO_CTIME"] = "still" # damage moves no change time, writing it here does
    base_two(m)
    edit(m)
    m.do("scan")
    m.do("backup", "Red")
    hit = 0
    for folder, _, names in sorted(os.walk(m.at("Red"))):
        for n in sorted(names):
            p = os.path.join(folder, n)
            if n in ("beach.jpg", "2020.md"):
                with open(p, "r+b") as f:
                    f.write(b"XX")
                hit += 1
            elif n in ("cover.jpg", "2019.md"):
                os.remove(p)
                hit += 1
    if hit < 4:
        raise RuntimeError("damaged: only %d copies found to damage" % hit)
    m.do("check", "Red", ok=(1, 2, 3))
    p = m.at("Photos/2021/snow.jpg")
    st = os.stat(p)
    with open(p, "r+b") as f:
        f.write(b"zz")
    os.utime(p, ns=(st.st_atime_ns, st.st_mtime_ns))
    m.do("scan", "--bitrot", ok=(0, 1, 2))
    m.lists += [("versions", "Photos", "2020/beach.jpg"), ("versions", "Photos", "cover.jpg")]


@made
def names(m):
    """Names that need care: quotes, line ends, two that look the same,
    spaces at the end, case, a name of an option."""
    m.root("Docs", {"it's \"quoted\".txt": "q", "two\nlines.txt": "l", "tab\there.txt": "t", "caf\u00e9.txt": "one",
                    "cafe\u0301.txt": "two", "end ": "space", "--json": "option", "100%.txt": "percent", "A.txt": "big a",
                    "a.txt": "small a", "$HOME.txt": "dollar", "Stra\u00dfe/b.txt": "b", "\u65e5\u672c/\u732b.txt": "cat"})
    m.do("new", m.at("Docs"))
    m.do("scan")
    m.drive("Red")
    m.do("drive-rename", "Red", "Ada's big drive")
    m.do("backup", m.at("Red"))
    m.write("Docs/it's \"quoted\".txt", "qq", 1)
    m.write("Docs/two\nlines.txt", "ll", 1)
    m.do("scan")
    m.lists += [("versions", "Docs", "caf\u00e9.txt"), ("versions", "Docs", "two\\nlines.txt"), ("versions", "Docs", "A.TXT")]


# ---- what is asked of each --------------------------------------------------------------------------

def commands(m):
    c = [("roots",), ("drives",), ("status",)]
    drives = {"empty": [], "no-drive": []}.get(m.name)
    if drives is None:
        rc, o, e = m.run("drives", m.db, "--json")
        drives = [d["label"] for d in json.loads(o)]
    c += [("status", d) for d in drives]
    c += [("sets",), ("need",), ("at-risk",), ("at-risk", "--all"), ("pending",), ("pending", "--all")]
    c += [("pending", d, "--all") for d in drives]
    c += [("preview", d) for d in drives]
    c += [("changed",)] + [("changed", d) for d in drives]
    c += [("deleted",), ("deleted", "--new"), ("largest",), ("largest", "3"), ("old-versions",), ("search", "2020"),
          ("search", "*.txt"), ("search", "nothing like it"), ("versions", "Docs", "letter.txt"), ("versions", "Docs", "work"),
          ("versions", "Docs", "no such file"), ("tree",), ("restore-plan",), ("restore-plan", "--root", "Docs"),
          ("restore-plan", "--deleted"), ("restore-plan", "--before", "2100-01-01"), ("skip",), ("stars",), ("places",),
          ("encrypted-folders",), ("target",), ("option",)]
    c += [("leftovers", d) for d in drives]
    for x in m.lists:
        if x not in c:
            c.append(x)
    return c


def record(name):
    m = Made(name)
    MAKERS[name](m)
    out = []
    for cmd in commands(m):
        for more in ((), ("--json",)):
            rc, o, e = m.run(cmd[0], m.db, *(cmd[1:] + more))
            if more:
                o = pretty(o)
            out.append("$ %s\n[exit %d]\n%s%s" % (" ".join(cmd + more).replace("\n", "\\n"), rc, o,
                                                  "".join("! " + l for l in e.splitlines(True))))
            if not out[-1].endswith("\n"):
                out[-1] += "\n"
    rc, o, e = m.run("export", m.db, m.at("list.csv"), "--replace", "--yes")
    with open(m.at("list.csv"), encoding="utf-8") as f:
        out.append("$ export\n[exit %d]\n%s%s" % (rc, f.read().replace("\r\n", "\n"), o + e))
    return normal("\n".join(out), m.base)


def one(name):
    shutil.rmtree(os.path.join(WORK, name), ignore_errors=True)
    path = os.path.join(KEPT, name + ".txt")
    try:
        got = record(name)
    except Exception as e:
        return name, "could not be made: %s" % e
    if UPDATE:
        with open(path, "w", encoding="utf-8", newline="\n") as f:
            f.write(got)
        return name, ""
    if not os.path.exists(path):
        return name, "has nothing kept: run with --update"
    with open(path, encoding="utf-8", newline="") as f:
        want = f.read()
    if got == want:
        return name, ""
    return name, "".join(difflib.unified_diff(want.splitlines(True), got.splitlines(True), "kept", "now", n=4))


def main():
    os.makedirs(WORK, exist_ok=True)
    os.makedirs(KEPT, exist_ok=True)
    unknown = [n for n in ONLY if n not in MAKERS]
    if unknown:
        sys.exit("no such database: %s; there are %s" % (", ".join(unknown), ", ".join(MAKERS)))
    todo, bad = ONLY or list(MAKERS), 0
    with concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        for name, wrong in pool.map(one, todo):
            if wrong:
                bad += 1
                lines = wrong.splitlines()
                print("==== %s\n%s%s" % (name, "\n".join(lines[:120]),
                                         "\n... %d more lines" % (len(lines) - 120) if len(lines) > 120 else ""))
    if bad:
        print("\n%d of %d databases answer differently. If that is meant, run %s with --update and read the diff." %
              (bad, len(todo), os.path.basename(__file__)))
        sys.exit(1)
    print("%s %d databases" % ("kept" if UPDATE else "the same answers on", len(todo)))


main()
