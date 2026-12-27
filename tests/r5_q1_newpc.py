#!/usr/bin/env python3
"""Random stories of a PC that is lost, and of the new one.

Weeks on a PC backed up to 2 or 3 drives: files edited, copied and renamed
over others, swapped, moved, deleted, folders renamed. Then a new PC: the
database is recovered from any of the drives, and the steps a person may take
(bring in what the other drives know, point a root at another folder, scan,
restore, copy by hand, catch up, back up) come in any order, some ended with
kill -9 part way.

In most of them the last backups before the loss are cut off: ended with
kill -9 at a random moment or at a random file, or a drive's folder gone in the
middle, on drives that are plain, encrypted, or encrypted with hidden names.
Some of those drives were wiped or emptied before and are being filled again,
and some files are edited between the scan and the backup, which copies them as
they are then. What must come back is held against what is really whole on the
drives, under its own name or still a temp name: the last version of each file,
where it is on any of them; else an older one that is; and a file of which no
drive has any is named until the person says that it is gone.

In a third of them a drive was wiped or emptied before that and filled again to
its end, and the database is recovered from another one first, whose list of
that drive is out of date. No copy on a drive is ever called damaged, or
replaced by ransomware: none is.

In some of them the database is put back from an earlier copy of it on the lost
PC, and goes on as a line of its own beside the other one's copies on the
drives; the passphrase is changed on the way; and on the new PC a part of the
files is there again before BRODALF is, as OneDrive brings them, or as somebody
copied them.

In half of them a folder is left out by a skip rule after some weeks, its files
worked on or deleted after that. In most of these the rule is taken off again
some weeks later, and may come back, and the folder is renamed, left out or
not. A restore of everything at the end brings back each that a drive holds as
it was backed up last, or it is listed.

After every step: nothing is claimed that is not so. At the end, whatever the
order was: every file is as the lost PC's last backup had it, a file that is
there besides was deleted on the lost PC, or had that name no more, and is
named as such; and each version that a drive holds is in the database.

Run as  r5_q1_newpc.py <brodalf-cli-hw> <empty work folder> [first seed, end]... [--keep]
(cli_fixture is taken from beside the program.)
"""
import os
import random
import shutil
import signal
import subprocess
import sys
import threading
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
FIXTURE = os.path.join(os.path.dirname(CLI), "cli_fixture")
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")
FOUND = [180, 286, 389, 407, 426]  # stories that found something, as they were
SEEDS = [n for a, b in zip(NUMS[::2], NUMS[1::2]) for n in range(a, b)] or list(range(40)) + FOUND
KEEP = "--keep" in sys.argv


LEFT = "Left out"  # the folder that a skip rule leaves out later


class Wrong(Exception):
    pass


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            p = os.path.join(d, n)
            with open(p, "rb") as f:
                out[os.path.relpath(p, top)] = f.read()
    return out


def short(data):
    return data if data is None or len(data) < 80 else "%d bytes" % len(data)


def sealed(n):
    """The size of the encrypted copy of n bytes (bd_sealed_size)."""
    return SEALED_HEAD + n + (n // SEALED_CHUNK + 1) * SEALED_TAG


SEALED_HEAD, SEALED_CHUNK, SEALED_TAG = 40, 65536, 16


def is_copy(name, temps=False):
    """A file in a drive's folder of the database that is no file of BRODALF's own."""
    base = os.path.basename(name)
    return "/" in name and (temps or not base.endswith(".brodalf-tmp")) and base != "BRODALF.media"


class Story:
    def __init__(self, seed):
        self.seed = seed
        self.on_drives = {}
        self.r3 = random.Random("cut %d" % seed)  # for the backups cut off before the loss
        self.cut_story = self.r3.random() < 0.7
        self.kinds = {}  # of a drive: "" plain, "enc", "hide"
        self.free = set()  # files whose last version is on no drive: they may be absent, or older
        self.r5 = random.Random("back %d" % seed)  # files that are on the new PC before the database is; another line; the passphrase
        self.lines = self.r5.random() < 0.3
        self.image = None
        self.told = set()  # files of which a take-in said that no drive has them
        self.at_fork = set()  # what was in any file when the database was put back: of these it sees no change
        self.change_secret = self.r5.random() < 0.5
        self.gone_said = False  # the person said that what is missing is gone
        self.r4 = random.Random("refill %d" % seed)  # drives filled again, and files edited after the scan
        self.r6 = random.Random("full refill %d" % seed)  # a drive emptied and filled again to its end, and an older one at hand first
        self.r7 = random.Random("skip %d" % seed)  # a folder left out later
        self.left = {}  # root/path in it -> what was backed up of it, the last at the end
        self.left_deleted = set()
        self.ruled = False
        self.r8 = random.Random("rules %d" % seed)  # the rule comes and goes, and the folder is renamed
        self.come_and_go = self.r8.random() < 0.75 and seed not in FOUND
        self.left_names = {}  # root -> the folder's name there
        self.left_was = {}    # root/path in it now -> the names it had
        self.refilled = None  # a drive that was: the database is recovered from it
        self.r = random.Random(seed)
        self.r2 = random.Random("more %d" % seed)  # for steps added later: the others stay as they were
        self.moves = 0
        self.said = ""
        self.unsure = self.asked = self.only_older = False
        self.again = False
        self.stuck = set()  # what a killed catch-up put aside, and is in the way, as it said
        self.by_hand = set()
        self.ahead = False  # a scan met files that are newer than all that was known: some are taken for others then
        self.dropped = False  # files were deleted that no scan has missed yet
        self.t = os.path.join(WORK, "s%d" % seed)
        shutil.rmtree(self.t, ignore_errors=True)
        self.n_drives = self.r.randint(2, 3)
        for d in ["pc", "home", "off", "tmp", "state"] + ["d%d" % i for i in range(self.n_drives)]:
            os.makedirs(os.path.join(self.t, d))
        self.roots = ["Docs"] if self.r.random() < 0.7 else ["Docs", "Pics"]
        self.db = self.p("pc/x.brodalf")
        self.count = 0
        self.log = []
        self.names = {}      # root/path -> contents it ever had there
        self.killed = 0
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"),
                        BRODALF_TEST_MOUNTS=self.p("none"), BRODALF_TEST_VOLUMES=";".join(self.drive(i) for i in range(self.n_drives)))
        for i in range(self.n_drives):
            self.kinds[i] = self.r3.choice(["", "", "enc", "hide"]) if self.cut_story else ""
        if any(self.kinds.values()):
            self.env.update(BRODALF_PASSPHRASE="correct-horse-9", BRODALF_NEW_PASSPHRASE="correct-horse-9")
        self.pc_is("S0")

    def p(self, *a):
        return os.path.join(self.t, *a)

    def drive(self, i):
        return self.p("d%d" % i)

    def pc_is(self, serial):
        hw = ["%s=WD|D%d|1000000000000|V%d|sd%d|i%d" % (self.drive(i), i, i, i, i) for i in range(self.n_drives)]
        self.env["BRODALF_TEST_HW"] = ";".join(hw + ["%s=PC|%s|1000000000000|%s|sdz|iz" % (self.p("pc"), serial, serial)])

    def say(self, line):
        self.log.append(line)

    def run(self, *args, kill=0.0, ok=(0, 2), env={}):
        self.say("$ " + " ".join(args).replace(self.t + "/", "") + "".join("  [%s=%s]" % kv for kv in env.items()))
        with open(self.p("tmp-out"), "w+b") as f:
            c = subprocess.Popen([CLI] + list(args), cwd=self.t, env=dict(self.env, **env), stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT)
            if kill:
                try:
                    c.wait(kill)
                except subprocess.TimeoutExpired:
                    c.send_signal(signal.SIGKILL)
            code = c.wait(120)
            f.seek(0)
            out = f.read().decode("utf-8", "replace")
        self.say("%s[%d]" % (out.replace(self.t + "/", ""), code))
        self.told |= {w.strip().split(" was never backed up there")[0] for w in out.splitlines() if " was never backed up there" in w}
        for word in ("looks hit by ransomware", "damaged on drive", "is damaged: it no longer", "are damaged: they no longer", "repaired:"):
            if word in out:
                raise Wrong("%s says: %s" % (args[0], word))
        if code == -signal.SIGKILL:
            self.killed += 1
        elif ok and code not in ok:
            raise Wrong("exit %d: %s" % (code, " ".join(args)))
        return code, out

    # ---- the old PC

    def text(self):
        self.count += 1
        return ("contents %d %s\n" % (self.count, "x" * self.r.randint(0, 30))).encode()

    def write(self, path, data):
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data)

    def files(self, top="pc"):
        out = []
        for root in self.roots:
            for d, _, names in os.walk(self.p(top, root)):
                out += [os.path.join(d, n) for n in names]
        return sorted(f for f in out if "/" + LEFT not in f)

    def folders(self):
        return [d for root in self.roots for d, _, _ in os.walk(self.p("pc", root)) if d != self.p("pc", root) and LEFT not in d]

    def place(self, name):
        return self.p("pc", self.r.choice(self.roots), self.r.choice(["", "a", "b", "c/d"]), name)

    def change(self):
        r, fs = self.r, self.files()
        if not fs:
            return self.write(self.place("f.txt"), self.text())
        f, g, k = r.choice(fs), r.choice(fs), r.random()
        short = lambda x: x.replace(self.p("pc") + "/", "")
        self.count += 1
        if k < 0.30:
            self.write(f, self.text())
            self.say("edit " + short(f))
        elif k < 0.40:
            self.write(self.place("n%d.txt" % self.count), self.text())
        elif k < 0.50:
            os.unlink(f)
            self.say("delete " + short(f))
        elif k < 0.60:
            to = os.path.join(os.path.dirname(f), "r%d.txt" % self.count)
            os.rename(f, to)
            self.say("rename %s to %s" % (short(f), short(to)))
        elif k < 0.66:
            to = self.place(os.path.basename(f))
            if os.path.exists(to):
                return
            os.makedirs(os.path.dirname(to), exist_ok=True)
            os.rename(f, to)
            self.say("move %s to %s" % (short(f), short(to)))
        elif k < 0.72 and self.old_names:
            to = r.choice(sorted(self.old_names))
            if os.path.exists(to) or os.path.isfile(os.path.dirname(to)):
                return
            os.makedirs(os.path.dirname(to), exist_ok=True)
            os.rename(f, to)
            self.say("rename %s to %s, a name another had" % (short(f), short(to)))
        elif k < 0.78 and self.folders():
            d = r.choice(self.folders())
            to = os.path.join(os.path.dirname(d), "g%d" % self.count)
            os.rename(d, to)
            self.say("rename folder %s to %s" % (short(d), short(to)))
        elif f == g:
            return
        elif k < 0.86:
            shutil.copy(f, g)
            self.say("copy %s over %s" % (short(f), short(g)))
        elif k < 0.94:
            os.replace(f, g)
            self.say("rename %s over %s" % (short(f), short(g)))
        else:
            os.rename(f, f + "~")
            os.rename(g, f)
            os.rename(f + "~", g)
            self.say("swap %s and %s" % (short(f), short(g)))

    def seen(self):
        for f in self.files():
            with open(f, "rb") as h:
                self.names.setdefault(os.path.relpath(f, self.p("pc")), set()).add(h.read())
            self.old_names.add(f)

    def back_up(self, to):
        args = ["backup", self.db] + [self.drive(i) for i in to] + ["--scan", "--accept-changes"]
        if "is left out of this backup" in self.run(*args)[1]:
            # So much of a folder changed that it could be another one.
            self.run("scan", self.db, *[x for root in self.roots for x in ("--gone", root)])
            self.run(*args)

    def old_pc(self):
        self.old_names = set()
        for root in self.roots:
            os.makedirs(self.p("pc", root))
        for i in range(self.r.randint(5, 10)):
            self.write(self.place("f%d.txt" % i), self.text())
        for root in self.roots:
            self.write(self.p("pc", root, "keep.txt"), self.text())
        self.run("new", self.db, *[self.p("pc", x) for x in self.roots])
        for i in range(self.n_drives):
            self.run("drive", self.db, self.drive(i), "D%d" % i, "--new", *{"": [], "enc": ["--encrypt"], "hide": ["--encrypt", "--hide-names"]}[self.kinds[i]])
        self.seen()
        if self.r7.random() < 0.5:
            for i in range(self.r7.randint(2, 5)):
                self.leave(self.r7.choice(self.roots) + "/%s/%sv%d.txt" % (LEFT, self.r7.choice(["", "in/"]), i))
        self.back_up(range(self.n_drives))
        for week in range(self.r.randint(2, 6)):
            self.left_week()
            for _ in range(self.r.randint(1, 5)):
                self.change()
            self.seen()
            to = self.r.sample(range(self.n_drives), self.r.randint(1, self.n_drives - 1))
            self.back_up(to)
            self.on_the_way()
        self.older = None
        if self.r6.random() < 0.35 and self.seed not in FOUND:
            self.fill_again()
        self.last = {}
        self.last = self.state()
        if self.cut_story:
            self.cut_off()
        self.held = self.copies()
        # Whole under a temp name: the backup was cut off before it gave them theirs.
        ever = [v for old in self.names.values() for v in old if len(v) > 60]
        plain, sizes = set(ever), {sealed(len(v)) for v in ever}
        self.temps = {at: v for at, v in self.copies(temps=True).items() if at not in self.held
                      and (len(v) in sizes if self.kinds[int(at[0][1:])] else v in plain)}

    def fill_again(self):
        """A drive is wiped, or its files are deleted by hand, and filled again to
        its end; the database is then recovered from another one first, which
        knows nothing of that."""
        i = self.r6.randrange(self.n_drives)
        self.older = self.r6.choice([x for x in range(self.n_drives) if x != i])
        for _ in range(self.r6.randint(0, 6)):
            self.change()
        self.seen()
        self.wipe(i, self.r6)
        self.back_up([i])
        self.say("(filled again: D%d)" % i)

    def leave(self, name):
        """Its contents are of a length no other file has: that tells them where they are encrypted."""
        data = ("left out %s %d " % (name, len(self.left.get(name, ())))).encode().ljust(300 + 10 * sum(map(len, self.left.values())) + len(self.left), b"-")
        self.write(self.p("pc", name), data)
        self.left.setdefault(name, []).append(data)

    def left_week(self):
        """The files of the folder that is left out later: worked on, then the
        rule, then worked on or deleted with no backup to see it."""
        r, names = self.r7, sorted(self.left)
        if not names:
            return
        if not self.ruled:
            if r.random() < 0.6:
                self.leave(r.choice(names))
            if r.random() < 0.6:
                self.ruled = True
                self.run("scan", self.db)  # what the rule finds is known
                for root in self.roots:
                    self.run("skip", self.db, "--root", root, "--add", "/%s/" % self.left_names.get(root, LEFT))
        elif self.come_and_go and self.r8.random() < 0.4:
            # The rule goes: what is there is backed up again from now on.
            self.ruled = False
            for name in names:
                if os.path.exists(self.p("pc", name)) and self.r8.random() < 0.4:
                    self.leave(name)
                elif os.path.exists(self.p("pc", name)):
                    with open(self.p("pc", name), "rb") as f:
                        if f.read() != self.left[name][-1]:
                            self.leave(name)
            for root in self.roots:
                self.run("skip", self.db, "--root", root, "--reset")
        elif r.random() < 0.3:
            self.write(self.p("pc", r.choice(names)), b"never seen by a backup")
        elif r.random() < 0.3:
            name = r.choice(names)
            if os.path.exists(self.p("pc", name)):
                os.unlink(self.p("pc", name))
                self.left_deleted.add(name)
                self.say("delete " + name)
        if self.come_and_go and self.r8.random() < 0.3:
            root = self.r8.choice(self.roots)
            was = self.left_names.get(root, LEFT)
            if os.path.isdir(self.p("pc", root, was)):
                self.count += 1
                to = self.left_names[root] = "%s %d" % (LEFT, self.count)
                os.rename(self.p("pc", root, was), self.p("pc", root, to))
                self.say("rename folder %s/%s to %s" % (root, was, to))
                for name in [x for x in names if x.startswith("%s/%s/" % (root, was))]:
                    now = "%s/%s/%s" % (root, to, name.split("/", 2)[2])
                    self.left[now] = self.left.pop(name)
                    self.left_was[now] = self.left_was.pop(name, []) + [name]
                    if name in self.left_deleted:
                        self.left_deleted.add(now)

    def on_the_way(self):
        if self.lines and self.image is None and self.r5.random() < 0.5:
            self.image = self.p("tmp", "image")
            shutil.copy(self.db, self.image)
            self.say("(the database is copied)")
        elif self.image and os.path.exists(self.image) and self.r5.random() < 0.6:
            os.replace(self.image, self.db)
            self.at_fork = {v for old in self.names.values() for v in old}
            for end in ("-wal", ".lock"):
                if os.path.exists(self.db + end):
                    os.unlink(self.db + end)
            self.say("(the database is put back from that copy)")
        if self.change_secret and any(self.kinds.values()) and self.r5.random() < 0.4:
            self.change_secret = False
            if self.image and os.path.exists(self.image):
                return  # two databases, each with a passphrase of its own, are another story
            self.env["BRODALF_NEW_PASSPHRASE"] = "another-horse-10"
            self.run("passphrase", self.db)
            self.env["BRODALF_PASSPHRASE"] = "another-horse-10"

    # ---- backups cut off before the loss

    def databases(self):
        return {os.path.join(d, n) for i in range(self.n_drives) for d, _, names in os.walk(self.drive(i)) for n in names
                if n.startswith("catalog-r") and n.endswith(".brodalf")}

    def whole(self, data):
        """Is a whole file with these contents on some drive? (Every one made
        here has a size of its own, by which it is told where it is encrypted.)"""
        for (label, name), have in self.on_drives.items():
            if have == data or (self.kinds[int(label[1:])] and len(data) > 60 and len(have) == sealed(len(data))):
                return True
        return False

    def state(self):
        out = {}
        for root in self.roots:
            out.update({root + "/" + k: v for k, v in tree(self.p("pc", root)).items() if not k.startswith(LEFT)})
        return out

    def empty(self, i):
        """The drive is wiped and set up again, or its files are deleted by hand."""
        self.refilled = i
        self.wipe(i, self.r4)

    def wipe(self, i, r):
        if r.random() < 0.6:
            shutil.rmtree(self.drive(i) + "/BRODALF")
            self.run("drive", self.db, self.drive(i), "--wiped", "D%d" % i, "--yes")
            return
        for box in os.listdir(self.drive(i) + "/BRODALF"):
            top = self.drive(i) + "/BRODALF/" + box
            for x in os.listdir(top) if os.path.isdir(top) else ():
                if os.path.isdir(top + "/" + x):
                    shutil.rmtree(top + "/" + x)
        self.say("emptied D%d" % i)
        self.run("check", self.db, self.drive(i))

    def cut_off(self):
        self.vague = {}
        r = self.r3
        big = [300]
        def text():
            self.count += 1
            big[0] += r.randint(1, 40)
            return os.urandom(big[0] if r.random() < 0.8 else 70000 + big[0])
        for turn in range(r.choice((1, 1, 2, 3))):
            few = any(len(tree(self.p("pc", root))) < 10 for root in self.roots)
            for _ in range(r.randint(3, 40)):
                fs = self.files()
                k = r.random()
                if k < 0.45 and fs:
                    self.write(r.choice(fs), text())
                elif k < 0.9 or not fs:
                    self.write(self.p("pc", r.choice(self.roots), r.choice(["", "a", "b", "c/d", "e"]), "m%d.dat" % self.count), text())
                elif k < 0.95:
                    os.unlink(r.choice(fs))
                else:
                    f = r.choice(fs)
                    os.rename(f, os.path.join(os.path.dirname(f), "q%d.dat" % self.count))
            self.seen()
            if few and "left as " in " ".join(self.run("scan", self.db)[1].split()):
                self.run("scan", self.db, *[x for root in self.roots for x in ("--gone", root)])
            to = r.sample(range(self.n_drives), r.randint(1, self.n_drives))
            args = ["backup", self.db] + [self.drive(i) for i in to] + ["--scan", "--accept-changes"]
            if self.refilled is None and self.r4.random() < 0.3:
                self.empty(self.r4.choice(to))
            state, edited = self.state(), {}
            if self.r4.random() < 0.5:
                # (Under a minute: a scan is done, and nothing asks for one more.)
                if "left as " in " ".join(self.run("scan", self.db)[1].split()):
                    self.run("scan", self.db, *[x for root in self.roots for x in ("--gone", root)])
                args.remove("--scan")
                for k in self.r4.sample(sorted(state), min(len(state), self.r4.randint(1, 8))):
                    self.write(self.p("pc", k), text())
                    self.say("edit after the scan " + k)
                edited = {k: v for k, v in self.state().items() if state.get(k) != v}
                self.seen()
            was, how = self.databases(), r.random()
            if how < 0.15:
                self.run(*args)  # to its end
            elif how < 0.45:
                self.run(*args, kill=r.uniform(0.01, 0.12))
            elif how < 0.75:
                self.run(*args, ok=(0, 2, -9), env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*BRODALF", "KILL_AT_RENAME_SKIP": str(r.randint(0, 40))})
            else:
                gone = r.choice(to)
                self.say("(D%d goes in the middle)" % gone)
                away = threading.Timer(r.uniform(0.01, 0.12), lambda: os.rename(self.drive(gone), self.p("off/d%d" % gone)))
                away.start()
                self.run(*args, ok=(0, 1, 2, 4, 5))
                away.join()
                os.rename(self.p("off/d%d" % gone), self.drive(gone))
            if self.refilled is not None and not any(d.startswith(self.drive(self.refilled) + "/") for d in self.databases()):
                # Cut off before it had anything, and maybe before the scan was done.
                self.run("backup", self.db, self.drive(self.refilled), "--accept-changes", *[x for x in args if x == "--scan"])
            if self.databases() - was:
                self.last = state  # that this is how the files were, a drive knows
            self.on_drives = self.copies(temps=True)
            for k, v in edited.items():
                if self.whole(v):
                    self.last[k] = v
                else:
                    self.vague[k] = v
        self.free = {k for k, v in self.last.items() if not self.whole(v)} | {k for k, v in self.vague.items() if self.state().get(k) == v and self.last.get(k) != v}
        self.say("(on no drive as they were last: %s)" % ", ".join(sorted(self.free)))

    # ---- the new one

    def now(self):
        out = {}
        for root in self.roots:
            out.update({root + "/" + k: v for k, v in tree(self.where[root]).items() if not k.startswith(LEFT)})
        return out

    def sql(self, text):
        secret = [self.env["BRODALF_PASSPHRASE"]] if any(self.kinds.values()) else []
        r = subprocess.run([FIXTURE, "sql", self.db, text] + secret, env=self.env, cwd=self.t, capture_output=True, text=True, timeout=60)
        if r.returncode:
            raise Wrong("cannot ask the database: " + r.stderr)
        return [line.split("\t") for line in r.stdout.splitlines()]

    def look(self):
        """What the database says now holds. (What it does not say is held at the end.)"""
        rows = self.sql("SELECT 'file', s.name||'/'||n.rel_path, n.unread, '' FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0 AND n.deleted=0"
                        " UNION ALL SELECT 'parted'||d.kind, s.name||'/'||n.rel_path, n.unread, COALESCE(d.rel_path,'') FROM parted d JOIN nodes n ON n.id=d.node_id JOIN sources s ON s.id=n.source_id")
        unsure = {name for name, in self.sql("SELECT s.name FROM sources s JOIN settings k ON k.key='catch_up.'||s.id")}
        rows = [x for x in rows if "/" + LEFT not in x[1]]
        now = self.now()
        for kind, name, unread, other in rows:
            root = name.split("/", 1)[0]
            # (Of two lines of the database one may say that a file changed in both.)
            if self.image and kind == "parted1":
                continue
            if not os.path.isdir(self.where[root]) and (kind != "file" or unread == "5"):
                raise Wrong("%s: %s %s, and the folder is not on this PC" % (name, kind, unread))
            # (What came by hand from a drive whose database is not known here
            # yet can be newer than all that is known.
            # So can what was there by itself.)
            # And one that was there by itself, under a name that was another
            # file's in the database recovered, is a change of that one.
            if kind == "parted1" and name in self.back and any(self.last.get(name) in old for n, old in self.names.items() if n != name):
                continue
            if kind == "parted1" and name not in self.mine and self.by_hand <= self.taken and not (name in self.back and len(self.taken) < self.n_drives):
                raise Wrong("%s is said to be changed here and elsewhere, and nobody changed it here" % name)
            if not self.steady or root in unsure:  # nobody looked at that folder yet
                continue
            # (Of a file that is on no drive the restore said so, and the scan
            # that comes next says that it is gone.)
            if kind == "file" and unread == "0" and name in self.free and self.said != "scan":
                continue
            if (kind != "file" and unread != "6" and name not in now) or (kind == "file" and (name in now) != (unread != "6")):
                raise Wrong("%s: %s %s, and it is %s" % (name, kind, unread, "there" if name in now else "not there"))
        return rows

    def step(self, what, kill=0.0):
        r, r2 = self.r, self.r2
        self.said = what
        if what == "take-in":
            away = [i for i in range(self.n_drives) if i not in self.taken]
            if not away:
                return
            i = r.choice(away)
            self.plug(i)
            if self.run("take-in", self.db, self.drive(i), kill=kill)[0] != -signal.SIGKILL:
                self.taken.add(i)
        elif what == "plug":
            away = [i for i in range(self.n_drives) if i not in self.plugged]
            if away:
                self.plug(r.choice(away))
        elif what == "root-move":
            root = r.choice(self.roots)
            to = self.p("pc", "new-" + root)
            if self.where[root] == to:
                return
            if os.path.isdir(self.where[root]):
                os.rename(self.where[root], to)
            else:
                os.makedirs(to)
            self.run("root-move", self.db, root, to)
            self.where[root] = to
        elif what == "folder again":
            # The same folder, with what is in it now, has another name.
            root = r2.choice(self.roots)
            if os.path.isdir(self.where[root]):
                self.moves += 1
                to = self.p("pc", "other%d-%s" % (self.moves, root))
                os.rename(self.where[root], to)
                self.run("root-move", self.db, root, to)
                self.where[root] = to
        elif what == "drop":
            # As it asks to: files deleted on the lost PC go here too.
            for name, in self.sql("SELECT s.name||'/'||n.rel_path FROM parted d JOIN nodes n ON n.id=d.node_id JOIN sources s ON s.id=n.source_id WHERE d.kind=3 ORDER BY 1"):
                root, rel = name.split("/", 1)
                if name not in self.mine and os.path.isfile(os.path.join(self.where[root], rel)):
                    os.unlink(os.path.join(self.where[root], rel))
                    self.say("deleted, as it was on the lost PC: " + name)
        elif what == "restore":
            for root in self.roots:
                os.makedirs(self.where[root], exist_ok=True)
                code = self.run("restore", self.db, self.where[root], "--root", root, kill=kill)[0]
                if code == -signal.SIGKILL:
                    return
            self.restored = True
        elif what == "by hand":
            i = r.choice(sorted(self.plugged))
            if self.kinds[i]:
                return
            top = self.drive(i) + "/BRODALF"
            for box in os.listdir(top):
                for root in self.roots:
                    src = os.path.join(top, box, root)
                    if os.path.isdir(src) and not os.path.exists(self.where[root]):
                        shutil.copytree(src, self.where[root])
                        self.by_hand.add(i)
                        self.say("copied %s by hand from %s" % (root, self.drive(i)))
        elif what == "edit":
            now = self.now()
            same = [k for k in sorted(now) if self.last.get(k) == now[k] and k not in self.mine]
            if not same:
                return
            k = r.choice(same)
            root, rel = k.split("/", 1)
            self.mine[k] = self.text()
            self.write(os.path.join(self.where[root], rel), self.mine[k])
            self.say("edit on the new PC: " + k)
        elif what == "backup":
            self.ahead |= not self.by_hand <= self.taken
            self.run("backup", self.db, *[self.drive(i) for i in sorted(self.plugged)], "--scan", "--accept-changes", kill=kill, ok=(0, 1, 2, 5))
        else:
            out = self.run(what, self.db, kill=kill, ok=(0, 1, 2) if what == "catch-up" else (0, 2))[1]
            self.stuck |= {w for w in out.split() if w.endswith(".brodalf-older")} if "Move that away and do this again" in out else set()
            # All of its files gone at once: the scan asks before it believes that.
            self.ahead |= not self.by_hand <= self.taken
            self.only_older = "back only as an older version" in out
            self.unsure = any(x in " ".join(out.split()) for x in ("was left as it was", "were left as they were"))

    def plug(self, i):
        if i not in self.plugged:
            os.rename(self.p("off/d%d" % i), self.drive(i))
            self.plugged.add(i)
            self.say("plugged in d%d" % i)

    def new_pc(self):
        r = self.r
        shutil.rmtree(self.p("pc"))
        os.makedirs(self.p("pc"))
        self.pc_is("S9")
        self.say("---- a new PC")
        self.where = {root: self.p("pc", root) for root in self.roots}
        self.mine = {}
        self.back = set()
        if self.r5.random() < 0.45:
            for root in self.roots:
                if self.r5.random() < 0.7:
                    share = self.r5.choice((0.3, 0.6, 0.9))
                    self.back |= {k for k in sorted(self.last) if k.startswith(root + "/") and self.r5.random() < share}
            for k in sorted(self.back):
                self.write(self.p("pc", k), self.last[k])
            self.say("there again by themselves: " + ", ".join(sorted(self.back)))
        self.restored = self.steady = False
        first = r.randrange(self.n_drives)
        if self.refilled is not None:
            first = self.refilled
        if self.older is not None:
            first = self.older
        for i in range(self.n_drives):
            if i != first:
                os.rename(self.drive(i), self.p("off/d%d" % i))
        # (With two lines of the database, the drive knows more than was opened.)
        self.plugged, self.taken = {first}, set() if self.image else {first}
        self.run("recover", self.drive(first), self.db)
        steps = ["take-in", "take-in", "restore", "restore", "scan", "scan", "catch-up", "backup", "plug"]
        steps += [x for x, chance in (("root-move", 0.3), ("by hand", 0.2), ("edit", 0.25), ("scan", 0.5), ("catch-up", 0.5)) if r.random() < chance]
        r.shuffle(steps)
        often = r.choice((0.1, 0.25, 0.6))
        for x in steps[:r.randint(3, len(steps))]:
            kill = r.uniform(0.004, 0.08) if r.random() < often else 0.0
            before = self.killed
            self.step(x, kill)
            self.dropped &= x != "scan" or self.killed != before or self.unsure
            self.steady = self.killed == before and x in ("scan", "catch-up") and not self.dropped
            self.look()
            for more in ("drop", "folder again"):
                if self.r2.random() < 0.15:
                    self.steady = False
                    self.dropped |= more == "drop"
                    self.step(more)
                    self.look()
        # and then all of it, to the end
        self.say("---- to the end")
        while len(self.taken) < self.n_drives:
            self.step("take-in")
            self.look()
        for x in ([] if self.restored else ["restore"]) + r.choice([["scan", "catch-up"], ["restore", "scan", "catch-up"], ["catch-up", "scan", "catch-up"], ["backup", "catch-up"]]) + ["scan"]:
            self.step(x)
            self.dropped &= x != "scan" or self.unsure
            self.steady = x in ("scan", "catch-up") and not self.dropped
            self.look()

    def end(self):
        now, s = self.now(), self.look()
        want = {k: v for k, v in self.last.items() if k not in self.free}
        want.update(self.mine)
        wrong = {k: now.get(k) for k in want if now.get(k) != want[k]}
        if wrong and self.stuck and not self.again:
            # As it asks to: that is moved away, and it is done again.
            self.again = True
            for top, _, names in os.walk(self.p("pc")):
                for n in names:
                    if n.endswith(".brodalf-older"):
                        os.replace(os.path.join(top, n), self.p("tmp", n))
            self.step("catch-up")
            self.step("scan")
            return self.end()
        if self.unsure and not self.asked and (wrong or any(x[2] in ("5", "6") for x in s)):
            # As it asks to, of a folder that has few of the files it should have.
            self.asked = True
            for x in ("restore", "scan", "catch-up", "scan"):
                self.step(x)
            if self.unsure:  # as few of them are on any drive
                self.gone_said = True
                self.run("scan", self.db, *[x for root in self.roots for x in ("--gone", root)])
                self.step("catch-up")
                self.step("scan")
            return self.end()
        # Edited here, and renamed on the lost PC: the edit is not lost.
        for k in [k for k in wrong if k in self.mine and self.mine[k] in now.values()]:
            del wrong[k]
        # Changed in both lines of the database: which is the later one it does not
        # know. The one is here, the other named.
        both = {name for kind, name, _, _ in s if kind == "parted1"} if self.image else set()
        wrong = {k: v for k, v in wrong.items() if k not in both}
        # Or each line gave the name to another file: both are here. Or only the
        # other line saw a change of it, as it had its earlier contents again.
        wrong = {k: v for k, v in wrong.items() if not (self.image and (want[k] in now.values() or want[k] in self.at_fork))}
        if wrong:
            raise Wrong("not as they were backed up last:\n" + "\n".join("  %s: %s, should be %s" % (k, short(v), short(want[k])) for k, v in sorted(wrong.items())))
        left = {name for kind, name, _, _ in s if kind == "parted3"}
        for k in left:
            if k in self.last:
                raise Wrong("%s is said to be deleted, and was not" % k)
        for k in now:
            if k in want or k in left:
                continue
            if k in self.free and now[k] in {v for old in self.names.values() for v in old}:
                continue
            # An older file that a killed catch-up had put aside may stay; and
            # what a killed restore had not named yet, when its folder or its
            # name is another one by the next restore.
            if self.killed and (k.endswith(".brodalf-older") and now[k] in self.names.get(k[:-14], ()) or k.endswith(".brodalf-tmp") and (self.moves or k[:-12] not in self.last)):
                continue
            if self.ahead and now[k] in self.names.get(k, ()):
                continue
            # It came to have this name in two ways: the file that was there again
            # by itself has it already, and the one it was before has the
            # same contents, under the name it had. Neither is a loss.
            if now[k] in self.names.get(k, set()) | {self.last.get(b) for b in self.back} and any(now.get(b) == now[k] == self.last[b] for b in self.back):
                continue
            if self.image and now[k] in {v for old in self.names.values() for v in old}:
                continue
            if any(m in k or now[k] == self.mine[m] for m in self.mine):
                continue
            raise Wrong("%s is there, was not, and that is not said: %s" % (k, short(now[k])))
        if self.only_older and not self.asked:
            # As it asks to: an older version, where no drive has the last one.
            self.asked = True
            for x in ("restore", "catch-up", "scan"):
                self.step(x)
            return self.end()
        self.older_or_named(now, s)
        behind = [x for x in s if x[2] == "5" or (x[2] == "6" and x[1] not in self.free) or x[0] == "parted2"]
        if behind:
            raise Wrong("still said to be behind: %s" % behind)
        self.versions()

    def left_end(self):
        """All that a drive held of the folder left out comes back in a restore of
        everything, as it was backed up last, or is listed as deleted."""
        if not self.left:
            return
        to = self.p("tmp", "all")
        out = self.run("restore", self.db, to)[1]
        got, listed = tree(to), self.run("deleted", self.db)[1]
        shutil.rmtree(to)
        sizes = {len(v) for at, v in self.held.items() if self.kinds[int(at[0][1:])]}
        plain = set(self.held.values())
        for name, had in sorted(self.left.items()):
            have = [v for v in had if v in plain or sealed(len(v)) in sizes]
            now = got.get(name if len(self.roots) > 1 else name.split("/", 1)[1])
            if not have or now == have[-1] or (self.image and now in have) or (name in self.left_was and have[-1] in got.values()):
                continue
            line = [x for x in listed.splitlines() if any(n + " (" in x for n in [name] + self.left_was.get(name, []))]
            if now is None and line and "left out" not in line[0] and "D" in line[0].split(": ")[-1] and "not in it: " in out:
                continue
            raise Wrong("%s, left out%s: a drive holds it, and a restore gives %s" % (name, " and then deleted" if name in self.left_deleted else "", short(now) if now else "nothing, and does not say so"))

    def copies(self, temps=False):
        """What is on the drives of files: (drive, place) and the contents."""
        out = {}
        for i in range(self.n_drives):
            for k, v in tree(self.drive(i) + "/BRODALF").items():
                name = k.split("/", 1)[-1]
                if is_copy(name, temps):
                    out["D%d" % i, name] = v
        return out

    def older_or_named(self, now, rows):
        """Of files whose last contents are on no drive: an older version that is
        whole on one is there; one that none has any of is named."""
        live = {x[1]: x[2] for x in rows if x[0] == "file"}
        for k in sorted(self.free):
            if k not in self.last or k in now or k in self.mine or self.killed or self.gone_said:
                continue
            others = {v for n, old in self.names.items() if n != k for v in old}
            if self.names.get(k, set()) & others:
                continue  # it was another file's before, or is
            if any(self.whole(v) for v in self.names.get(k, ())):
                raise Wrong("%s is not there, and a drive has an older version of it" % k)
            # What a drive's copy brings in after the folder was looked into may be
            # of a PC that is still in use: that says it once.
            if live.get(k) != "6" and k not in self.told:
                raise Wrong("%s is not there, was never backed up, and is not named" % k)

    def versions(self):
        """Each copy that was on a drive when the PC was lost is in the database."""
        if self.image:
            # Two contents that the lines say are at one place: neither counts
            # until a check looked.
            for i in range(self.n_drives):
                self.run("check", self.db, self.drive(i))
        known = {(m, p) for m, p in self.sql("SELECT m.label, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id WHERE c.state='ok'")}
        bad = self.sql("SELECT m.label, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id WHERE c.state='bad'")
        if bad:
            raise Wrong("said to be damaged: %s" % bad)
        now = self.copies()
        for at, data in self.held.items():
            if now.get(at) != data:
                raise Wrong("the copy %s %s was changed" % at)
            enc = self.kinds[int(at[0][1:])]
            if at not in known and not any(at[0] == other[0] and (data == now[other] or enc and len(data) == len(now[other])) for other in known if other in now):
                raise Wrong("the database does not know the copy %s %s: %s" % (at + (short(data),)))
        named = {(m, p) for m, p in self.sql("SELECT m.label, f.path_on_media FROM unlisted_files f JOIN media m ON m.id=f.media_id")}
        for at, data in self.temps.items():
            enc = self.kinds[int(at[0][1:])]
            if at not in named and not any(at[0] == other[0] and other in now and (data == now[other] or enc and len(data) == len(now[other])) for other in known):
                raise Wrong("a whole file under a temp name neither came back nor is named: %s %s: %s" % (at + (short(data),)))


def main():
    os.makedirs(WORK, exist_ok=True)
    failed, killed, began = [], 0, time.time()
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.old_pc()
            s.new_pc()
            s.end()
            s.left_end()
        except Wrong as e:
            failed.append(seed)
            s.say("WRONG: %s" % e)
            print("FAIL: seed %d: %s" % (seed, e))
            sys.stdout.flush()
        killed += s.killed
        with open(s.p("story.txt"), "w") as f:
            f.write("\n".join(s.log))
        if not KEEP and seed not in failed:
            shutil.rmtree(s.t)
    print("%d stories, %d steps killed, %d wrong%s, %.0f s" % (len(SEEDS), killed, len(failed), " " + str(failed) if failed else "", time.time() - began))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
