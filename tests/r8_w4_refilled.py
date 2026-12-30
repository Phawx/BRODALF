#!/usr/bin/env python3
"""A drive that was emptied and filled again, met by a database from before.

Red and Blue have everything, and Blue goes into a drawer. Files are edited,
made and deleted; Red is wiped, set up again and filled. The PC is lost, and
the database is recovered from Blue, whose list of Red is long out of date.
Then Red is plugged in. Its own copy of the database knows what is on it:

 - there is no word of ransomware or of damage, by any command, whatever comes
   first: a look, a check, a backup, bringing in what Red knows;
 - none of those puts an older file in the place of a newer one on Red;
 - in the end each file is as the lost PC had it last.

And what is wrong with such a drive is told all the same: files that ransomware
replaced, single ones that the disk damaged, or that are gone. Where Red's copy
of the database is damaged, or wants a passphrase nobody gave, that is said,
and there is no alarm for what may be newer files. When the refill was cut off,
its copy of the database is older than the files. And two PCs that use one
drive, each with its own database, tell each other's files from damage.

Run as  r8_w4_refilled.py <brodalf-cli-hw> <empty work folder> [part of a story's name] [--keep]
"""
import glob
import os
import random
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
KEEP = "--keep" in sys.argv
ONLY = [a for a in sys.argv[3:] if not a.startswith("--")]
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")
KINDS = {"plain": [], "enc": ["--encrypt"], "hide": ["--encrypt", "--hide-names"]}
SECRET = {"BRODALF_PASSPHRASE": "correct-horse-9", "BRODALF_NEW_PASSPHRASE": "correct-horse-9"}
BAD = ("damaged on", "looks hit", "is damaged", "are damaged", "another size", "repaired")


class Wrong(Exception):
    pass


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), top)] = f.read()
    return out


class PC:
    def __init__(self, name, red="plain", blue="plain", files=60, stick=False):
        self.t = os.path.join(WORK, name)
        shutil.rmtree(self.t, ignore_errors=True)
        for d in ("pc/Docs", "home", "tmp", "state", "Red", "off"):
            os.makedirs(self.p(d))
        os.makedirs(self.p("Blue"))
        self.r = random.Random(name)
        self.docs, self.db, self.red, self.blue = self.p("pc/Docs"), self.p("pc/x.brodalf"), self.p("Red"), self.p("Blue")
        self.log = []
        hw = ["%s=WD|%s|1000000000000|V%s|s%s|i%s" % (self.p(d), d, d, d, d) for d in ("Red", "Blue", "pc", "pc2")]
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"), BRODALF_TEST_MOUNTS=self.p("none"),
                        BRODALF_TEST_VOLUMES=self.red + ";" + self.blue, BRODALF_TEST_HW=";".join(hw))
        if red != "plain" or blue != "plain":
            self.env.update(SECRET)
        if stick:
            self.red_is("", "1111-AAAA")
        for i in range(files):
            self.write("doc%d.txt" % i, 200 + 7 * i)
        self.run("new", self.db, self.docs)
        self.run("drive", self.db, self.red, "Red", "--new", *KINDS[red])
        self.run("drive", self.db, self.blue, "Blue", "--new", *KINDS[blue])
        self.run("scan", self.db)
        self.run("backup", self.db, self.red)
        self.run("backup", self.db, self.blue)
        self.away("Blue")

    def p(self, *a):
        return os.path.join(self.t, *a)

    def write(self, name, size, top=None):
        path = os.path.join(top or self.docs, name)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(self.r.randbytes(size))

    def run(self, *args, ok=(0, 2), clean=True, env={}, but=()):
        r = subprocess.run([CLI] + list(args), cwd=self.t, env=dict(self.env, **env), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode("utf-8", "replace")
        self.log.append("$ %s\n%s[%d]" % (" ".join(args).replace(self.t + "/", ""), out.replace(self.t + "/", ""), r.returncode))
        if ok and r.returncode not in ok:
            raise Wrong("exit %d: %s" % (r.returncode, " ".join(args)))
        if clean:
            told = out.replace("whether they are damaged or newer", "").replace("whether it is newer or damaged", "").replace("whether it is damaged or newer", "")
            for word in BAD:
                if word in told and word not in but:
                    raise Wrong("%s says: %s" % (args[0], word))
        return out

    def red_is(self, serial, volume, table="gpt:stick-1/1000000000000"):
        """What the disk of Red says of itself: formatted, a disk keeps its partition
        table's ID."""
        parts = [x for x in self.env["BRODALF_TEST_HW"].split(";") if not x.startswith(self.red + "=")]
        self.env["BRODALF_TEST_HW"] = ";".join(parts + ["%s=Stick|%s|1000000000000|%s|sRed|%s" % (self.red, serial, volume, table)])

    def away(self, drive):
        os.rename(self.p(drive), self.p("off", drive))

    def here(self, drive):
        os.rename(self.p("off", drive), self.p(drive))

    def on_red(self):
        """The contents on Red, by their place."""
        return {k: v for k, v in tree(glob.glob(self.red + "/BRODALF/*-*")[0]).items() if "/" in k}

    def box(self):
        return glob.glob(self.red + "/BRODALF/*-*")[0]

    def copies(self):
        return sorted(self.on_red())

    def newest_db(self):
        return max(glob.glob(self.box() + "/catalog-r*.brodalf"), key=lambda p: int(os.path.basename(p)[9:].split("-")[0].split(".")[0]))

    def work(self, edited=20, new=3, deleted=2, same_size=5):
        """Files change, and Red is emptied."""
        for i in range(edited):
            self.write("doc%d.txt" % i, 200 + 7 * i if i < same_size else 900 + 3 * i)
        for i in range(new):
            self.write("sub/new%d.txt" % i, 50 + i)
        for i in range(deleted):
            os.unlink(os.path.join(self.docs, "doc%d.txt" % (50 + i)))
        shutil.rmtree(self.red + "/BRODALF")
        self.run("drive", self.db, self.red, "--wiped", "Red", "--yes")

    def refill(self):
        self.run("backup", self.db, self.red, "--scan", "--accept-changes")
        if "0 damaged, 0 missing" not in self.run("check", self.db, self.red, but=("is damaged",)):
            raise Wrong("the refill is not whole")

    def lose(self):
        self.want = tree(self.docs)
        self.away("Red")
        shutil.rmtree(self.p("pc"))
        os.makedirs(self.p("pc"))
        self.here("Blue")
        self.run("recover", self.blue, self.db)
        self.run("restore", self.db, self.docs, "--root", "Docs")
        self.run("scan", self.db)

    def lost_pc(self, **how):
        self.work(**how)
        self.refill()
        self.lose()
        self.here("Red")

    def take_in(self, env={}):
        out = self.run("take-in", self.db, self.red, env=env)
        if "no drive has" in out or "no version" in out:
            raise Wrong("taking in says that something is on no drive:\n" + out)
        # The other PC accepted many changed files (--accept-changes): so here.
        self.run("catch-up", self.db, "--accept-changes")
        self.run("scan", self.db)

    def all_there(self, but=()):
        self.run("restore", self.db, self.docs, "--root", "Docs")
        now = tree(self.docs)
        # Deleted on the lost PC, and still here: the person is asked.
        wrong = [k for k, v in self.want.items() if k not in but and now.get(k) != v]
        if wrong:
            raise Wrong("%d of %d files are not as they were last: %s" % (len(wrong), len(self.want), wrong[:5]))

    def whole_after(self):
        """The usual next steps find and change nothing that is not so."""
        before = self.on_red()
        self.run("backup", self.db, self.red, "--scan", "--accept-changes")
        out = self.run("check", self.db, self.red)
        if " 0 damaged, 0 missing" not in out:
            raise Wrong("a check says: " + out)
        self.kept(before)

    def kept(self, before):
        now = self.on_red()
        for k, v in before.items():
            if now.get(k) != v:
                raise Wrong("%s on Red is not what it was" % k)


def says(out, *words):
    flat = " ".join(out.split())
    for w in words:
        if w not in flat:
            raise Wrong("it does not say: %s\n%s" % (w, out))


def never(out, *words):
    flat = " ".join(out.split())
    for w in words:
        if w in flat:
            raise Wrong("it says: %s\n%s" % (w, out))


# ---- whole drives

def take_in_first(pc):
    pc.lost_pc()
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def look_first(pc):
    pc.lost_pc()
    says(pc.run("need", pc.db), "not there any more", "That is no damage", "take-in")
    never(pc.run("need", pc.db), "not there any more")  # once
    never(pc.run("status", pc.db, pc.red), "missing or damaged")
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def check_first(pc):
    pc.lost_pc()
    says(pc.run("check", pc.db, pc.red, ok=(0,)), "0 damaged, 0 missing")
    pc.run("verify", pc.db, pc.red)
    pc.run("leftovers", pc.db, pc.red)
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def backup_first(pc):
    """What Red knows is not brought in, and the older files are backed up."""
    pc.lost_pc()
    before = pc.on_red()
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes")
    pc.kept(before)
    pc.run("check", pc.db, pc.red)
    pc.kept(before)
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def restored_first(pc):
    """The older files are brought back once more while Red is there."""
    pc.lost_pc()
    shutil.rmtree(pc.docs)
    os.makedirs(pc.docs)
    pc.run("restore", pc.db, pc.docs, "--root", "Docs")
    before = pc.on_red()
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes")
    pc.kept(before)
    pc.take_in()
    pc.all_there()


def all_changed(pc):
    """None of the copies that the database lists is there."""
    pc.lost_pc(edited=60, deleted=0)
    pc.run("need", pc.db)
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def two_pcs(pc):
    """The other PC has its own database, from a copy of this one, and wiped
    and filled the drive that both use."""
    shutil.copytree(pc.p("pc"), pc.p("pc2"))
    db, docs = pc.db, pc.docs
    for i in range(30, 40):
        pc.write("doc%d.txt" % i, 2000 + i)  # here, on Red too, before the other one empties it
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes")
    pc.db, pc.docs = pc.p("pc2/x.brodalf"), pc.p("pc2/Docs")
    pc.run("root-move", pc.db, "Docs", pc.docs)
    pc.run("scan", pc.db)
    pc.run("need", pc.db)
    pc.work()
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes")
    theirs = tree(pc.docs)
    before = pc.on_red()
    pc.db, pc.docs = db, docs
    pc.run("need", pc.db)
    says(pc.run("check", pc.db, pc.red, ok=(0,)), "0 damaged, 0 missing")
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes")
    pc.run("check", pc.db, pc.red)
    pc.kept(before)
    mine = tree(pc.docs)
    before = pc.on_red()
    # And back at the other one, which knows nothing of what this one put there.
    pc.db, pc.docs = pc.p("pc2/x.brodalf"), pc.p("pc2/Docs")
    pc.run("need", pc.db)
    says(pc.run("check", pc.db, pc.red, ok=(0,)), "0 damaged, 0 missing")
    pc.kept(before)
    if tree(docs) != mine or tree(pc.docs) != theirs:
        raise Wrong("files on a PC changed")


def formatted_stick(pc):
    """A disk with no serial number, which formatting gave another volume."""
    pc.red_is("", "2222-BBBB")
    pc.lost_pc()
    never(pc.run("need", pc.db), "different disk", "cloning")
    never(pc.run("drives", pc.db), "do not count")
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def formatted_stick_locked(pc):
    """The same, and the passphrase that tells so comes later."""
    pc.red_is("", "2222-BBBB")
    pc.work()
    pc.refill()
    for k in SECRET:
        pc.env.pop(k, None)
    pc.lose()
    pc.here("Red")
    pc.run("need", pc.db)
    pc.env.update(SECRET)
    pc.take_in()
    never(pc.run("drives", pc.db), "do not count")
    pc.all_there()
    pc.whole_after()


def cloned_stick(pc):
    """A copy of the refilled disk on another one is told as before."""
    pc.red_is("", "2222-BBBB")
    pc.lost_pc()
    pc.red_is("", "3333-CCCC", "gpt:stick-2/1000000000000")
    says(pc.run("need", pc.db), "do not count until")


def nameless_stick(pc):
    """Nothing at all says that the formatted disk is the one it was: it may be another one,
    and what was on that is kept on record until a check."""
    pc.red_is("", "1111-AAAA", "")
    pc.run("need", pc.db)
    pc.red_is("", "2222-BBBB", "")
    pc.lost_pc()
    says(pc.run("need", pc.db), "do not count until")
    pc.run("take-in", pc.db, pc.red)
    pc.run("check", pc.db, pc.red, ok=(0, 2))
    never(pc.run("drives", pc.db), "do not count")
    pc.take_in()
    pc.all_there()


# ---- what is wrong with one is told

def hit(pc, rename):
    for k in pc.copies():
        path = os.path.join(pc.box(), k)
        size = os.path.getsize(path)
        if rename:
            os.unlink(path)
            path += ".locked"
        with open(path, "wb") as f:
            f.write(pc.r.randbytes(size + 32))


def ransomware(pc, rename=False, more=()):
    pc.lost_pc()
    hit(pc, rename)
    says(pc.run("need", pc.db, clean=False, env=dict(more)), "looks hit by ransomware")
    says(pc.run("backup", pc.db, pc.red, clean=False, ok=None), "ransomware")


def ransomware_renames(pc):
    ransomware(pc, True)


def ransomware_only_new(pc):
    """Files that only Red's own list knows are replaced, nothing else."""
    pc.lost_pc(new=30)
    for k in pc.copies():
        if "new" in k:
            pc.write(k, 5000, pc.box())
    says(pc.run("need", pc.db, clean=False), "looks hit by ransomware")


def ransomware_and_db(pc):
    pc.lost_pc()
    hit(pc, False)
    pc.write(pc.newest_db(), 30000)
    says(pc.run("need", pc.db, clean=False), "looks hit by ransomware")


def damaged_one(pc):
    pc.lost_pc()
    for name in ("doc2.txt", "doc12.txt", "doc40.txt"):  # changed in one size, in another, and not at all
        path = os.path.join(pc.box(), "Docs", name)
        size = os.path.getsize(path)
        with open(path, "r+b") as f:
            f.seek(size // 2)
            f.write(b"\0" * 16)
    os.unlink(os.path.join(pc.box(), "Docs", "doc45.txt"))
    never(pc.run("need", pc.db, clean=False), "ransomware")
    pc.run("take-in", pc.db, pc.red, clean=False)
    out = pc.run("check", pc.db, pc.red, clean=False)
    says(out, "Docs/doc2.txt", "Docs/doc12.txt", "Docs/doc40.txt", "3 damaged, 1 missing")
    pc.run("catch-up", pc.db, "--accept-changes", clean=False)
    pc.all_there(but=("doc2.txt", "doc12.txt"))


# ---- its copy of the database says too little

def cut(pc, edit=False):
    """The refill is cut off: the copy there is older than the files."""
    pc.work()
    pc.run("scan", pc.db)
    if edit:
        for i in range(10, 16):
            pc.write("doc%d.txt" % i, 3000 + i)
    pc.run("backup", pc.db, pc.red, "--accept-changes", ok=None, env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*BRODALF", "KILL_AT_RENAME_SKIP": "40"})
    sizes = {os.path.getsize(os.path.join(pc.box(), k)) for k in pc.on_red()}
    pc.want = {k: v for k, v in tree(pc.docs).items() if len(v) in sizes and k.endswith(".txt")}
    want = pc.want
    if len(want) < 20:
        raise Wrong("the backup was cut off too early: %d" % len(want))
    pc.lose()
    pc.want = want
    pc.here("Red")
    pc.run("need", pc.db)
    out = pc.run("check", pc.db, pc.red)
    never(out, " 1 damaged")
    says(out, " 0 damaged")
    pc.run("take-in", pc.db, pc.red)
    pc.run("catch-up", pc.db, "--accept-changes")
    pc.run("scan", pc.db)
    pc.all_there()
    pc.whole_after()


def cut_edited(pc):
    cut(pc, True)


def cut_and_ransomware(pc):
    pc.work()
    pc.run("scan", pc.db)
    pc.run("backup", pc.db, pc.red, "--accept-changes", ok=None, env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*BRODALF", "KILL_AT_RENAME_SKIP": "40"})
    pc.lose()
    pc.here("Red")
    hit(pc, False)
    says(pc.run("need", pc.db, clean=False), "looks hit by ransomware")


def db_damaged(pc, where=0.5):
    pc.lost_pc()
    path = pc.newest_db()
    with open(path, "r+b") as f:
        f.seek(int(os.path.getsize(path) * where))
        f.write(b"\xa5" * 600)
    before = pc.on_red()
    but = ("is damaged", "are damaged")  # said of the copy of the database, or that it cannot be told
    out = pc.run("need", pc.db, but=but)
    says(out, "may be newer or damaged, which cannot be told")
    pc.run("take-in", pc.db, pc.red, ok=None, but=but)
    pc.run("need", pc.db, but=but)
    out = pc.run("check", pc.db, pc.red, but=but)
    never(out, "damaged on")
    pc.run("backup", pc.db, pc.red, "--scan", "--accept-changes", but=but)
    pc.kept(before)
    pc.run("check", pc.db, pc.red, but=but)
    pc.kept(before)


def db_start_damaged(pc):
    db_damaged(pc, 0.0)


def no_passphrase(pc):
    """Red is encrypted, Blue is not, and nobody gave the passphrase."""
    pc.work()
    pc.refill()
    for k in SECRET:
        pc.env.pop(k, None)
    # (Blue's database has the wrapped key; reading Blue needs none.)
    pc.lose()
    pc.here("Red")
    before = pc.on_red()
    out = pc.run("need", pc.db, but=("is damaged", "are damaged"))
    pc.run("take-in", pc.db, pc.red, ok=None)
    pc.run("check", pc.db, pc.red, ok=None)
    pc.kept(before)
    pc.env.update(SECRET)
    pc.take_in()
    pc.all_there()
    pc.whole_after()


def no_passphrase_ransomware(pc):
    pc.work()
    pc.refill()
    for k in SECRET:
        pc.env.pop(k, None)
    pc.lose()
    pc.here("Red")
    hit(pc, False)
    says(pc.run("need", pc.db, clean=False), "looks hit by ransomware")


STORIES = []
for f in (take_in_first, look_first, check_first, backup_first, restored_first, all_changed, two_pcs, ransomware, ransomware_only_new, damaged_one, cut, cut_edited, cut_and_ransomware, db_damaged,
          db_start_damaged, ransomware_and_db):
    for kind in ("plain", "enc", "hide"):
        if f in (all_changed, two_pcs, cut_and_ransomware, db_start_damaged) and kind == "enc":
            continue
        if kind != "plain" and f in (ransomware_only_new, damaged_one):
            continue  # they pick files by their names
        STORIES.append((f, kind, kind if f in (two_pcs, check_first) else "plain"))
STORIES += [(ransomware_renames, "plain", "plain"), (no_passphrase, "enc", "plain"), (no_passphrase, "hide", "plain"), (no_passphrase_ransomware, "enc", "plain"), (formatted_stick, "plain", "plain"),
            (formatted_stick, "hide", "plain"), (formatted_stick_locked, "enc", "plain"), (cloned_stick, "plain", "plain"),
            (nameless_stick, "plain", "plain")]


def main():
    bad = []
    for f, red, blue in STORIES:
        name = "%s-%s" % (f.__name__, red)
        if ONLY and not any(o in name for o in ONLY):
            continue
        pc = None
        try:
            pc = PC(name, red, blue, stick="stick" in name)
            f(pc)
        except (Wrong, subprocess.TimeoutExpired) as e:
            print("==== %s: %s" % (name, e))
            bad.append(name)
            if pc and KEEP:
                print("\n".join(pc.log[-14:]))
        if pc and not KEEP:
            shutil.rmtree(pc.t, ignore_errors=True)
    print("%d stories, %d wrong%s" % (len(STORIES), len(bad), ": " + ", ".join(bad) if bad else ""))
    return 1 if bad else 0


sys.exit(main())
