#!/usr/bin/env python3
"""Random stories of a PC that is lost, and of the new one.

Weeks on a PC backed up to 2 or 3 drives: files edited, copied and renamed
over others, swapped, moved, deleted, folders renamed. Then a new PC: the
database is recovered from any of the drives, and the steps a person may take
(bring in what the other drives know, point a root at another folder, scan,
restore, copy by hand, catch up, back up) come in any order, some ended with
kill -9 part way.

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
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
FIXTURE = os.path.join(os.path.dirname(CLI), "cli_fixture")
SEEDS = [n for a, b in zip(NUMS[::2], NUMS[1::2]) for n in range(a, b)] or list(range(40)) + [180]
KEEP = "--keep" in sys.argv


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


class Story:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.r2 = random.Random("more %d" % seed)  # for steps added later: the others stay as they were
        self.moves = 0
        self.unsure = False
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

    def run(self, *args, kill=0.0, ok=(0, 2)):
        self.say("$ " + " ".join(args).replace(self.t + "/", ""))
        with open(self.p("tmp-out"), "w+b") as f:
            c = subprocess.Popen([CLI] + list(args), cwd=self.t, env=self.env, stdin=subprocess.DEVNULL, stdout=f, stderr=subprocess.STDOUT)
            if kill:
                try:
                    c.wait(kill)
                except subprocess.TimeoutExpired:
                    c.send_signal(signal.SIGKILL)
            code = c.wait(120)
            f.seek(0)
            out = f.read().decode("utf-8", "replace")
        self.say("%s[%d]" % (out.replace(self.t + "/", ""), code))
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
        return sorted(out)

    def folders(self):
        return [d for root in self.roots for d, _, _ in os.walk(self.p("pc", root)) if d != self.p("pc", root)]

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
            self.run("drive", self.db, self.drive(i), "D%d" % i, "--new")
        self.seen()
        self.back_up(range(self.n_drives))
        for week in range(self.r.randint(2, 6)):
            for _ in range(self.r.randint(1, 5)):
                self.change()
            self.seen()
            to = self.r.sample(range(self.n_drives), self.r.randint(1, self.n_drives - 1))
            self.back_up(to)
        self.last = {}
        for root in self.roots:
            self.last.update({root + "/" + k: v for k, v in tree(self.p("pc", root)).items()})
        self.held = self.copies()

    # ---- the new one

    def now(self):
        out = {}
        for root in self.roots:
            out.update({root + "/" + k: v for k, v in tree(self.where[root]).items()})
        return out

    def sql(self, text):
        r = subprocess.run([FIXTURE, "sql", self.db, text], env=self.env, cwd=self.t, capture_output=True, text=True, timeout=60)
        if r.returncode:
            raise Wrong("cannot ask the database: " + r.stderr)
        return [line.split("\t") for line in r.stdout.splitlines()]

    def look(self):
        """What the database says now holds. (What it does not say is held at the end.)"""
        rows = self.sql("SELECT 'file', s.name||'/'||n.rel_path, n.unread, '' FROM nodes n JOIN sources s ON s.id=n.source_id WHERE n.is_dir=0 AND n.deleted=0"
                        " UNION ALL SELECT 'parted'||d.kind, s.name||'/'||n.rel_path, n.unread, COALESCE(d.rel_path,'') FROM parted d JOIN nodes n ON n.id=d.node_id JOIN sources s ON s.id=n.source_id")
        unsure = {name for name, in self.sql("SELECT s.name FROM sources s JOIN settings k ON k.key='catch_up.'||s.id")}
        now = self.now()
        for kind, name, unread, other in rows:
            root = name.split("/", 1)[0]
            if not os.path.isdir(self.where[root]) and (kind != "file" or unread == "5"):
                raise Wrong("%s: %s %s, and the folder is not on this PC" % (name, kind, unread))
            # (What came by hand from a drive whose database is not known here
            # yet can be newer than all that is known.)
            if kind == "parted1" and name not in self.mine and self.by_hand <= self.taken:
                raise Wrong("%s is said to be changed here and elsewhere, and nobody changed it here" % name)
            if not self.steady or root in unsure:  # nobody looked at that folder yet
                continue
            if (kind != "file" and unread != "6" and name not in now) or (kind == "file" and (name in now) != (unread != "6")):
                raise Wrong("%s: %s %s, and it is %s" % (name, kind, unread, "there" if name in now else "not there"))
        return rows

    def step(self, what, kill=0.0):
        r, r2 = self.r, self.r2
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
        self.restored = self.steady = False
        first = r.randrange(self.n_drives)
        for i in range(self.n_drives):
            if i != first:
                os.rename(self.drive(i), self.p("off/d%d" % i))
        self.plugged, self.taken = {first}, {first}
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
        want = dict(self.last)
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
        # Edited here, and renamed on the lost PC: the edit is not lost.
        for k in [k for k in wrong if k in self.mine and self.mine[k] in now.values()]:
            del wrong[k]
        if wrong:
            raise Wrong("not as they were backed up last:\n" + "\n".join("  %s: %r, should be %r" % (k, v, want[k]) for k, v in sorted(wrong.items())))
        left = {name for kind, name, _, _ in s if kind == "parted3"}
        for k in left:
            if k in self.last:
                raise Wrong("%s is said to be deleted, and was not" % k)
        for k in now:
            if k in want or k in left:
                continue
            # An older file that a killed catch-up had put aside may stay; and
            # what a killed restore had not named yet, when its folder is
            # another one by the next restore.
            if self.killed and (k.endswith(".brodalf-older") and now[k] in self.names.get(k[:-14], ()) or k.endswith(".brodalf-tmp") and self.moves):
                continue
            if self.ahead and now[k] in self.names.get(k, ()):
                continue
            if any(m in k or now[k] == self.mine[m] for m in self.mine):
                continue
            raise Wrong("%s is there, was not, and that is not said: %r" % (k, now[k]))
        behind = [x for x in s if x[2] in ("5", "6") or x[0] == "parted2"]
        if behind:
            raise Wrong("still said to be behind: %s" % behind)
        self.versions()

    def copies(self):
        """What is on the drives of files: (drive, place) and the contents."""
        out = {}
        for i in range(self.n_drives):
            for k, v in tree(self.drive(i) + "/BRODALF").items():
                name = k.split("/", 1)[-1]
                if "/" in name:
                    out["D%d" % i, name] = v
        return out

    def versions(self):
        """Each copy that was on a drive when the PC was lost is in the database."""
        known = {(m, p) for m, p in self.sql("SELECT m.label, c.path_on_media FROM copies c JOIN media m ON m.id=c.media_id WHERE c.state='ok'")}
        now = self.copies()
        for at, data in self.held.items():
            if now.get(at) != data:
                raise Wrong("the copy %s %s was changed" % at)
            if at not in known and not any(at[0] == other[0] and data == now[other] for other in known if other in now):
                raise Wrong("the database does not know the copy %s %s: %r" % (at + (data,)))


def main():
    os.makedirs(WORK, exist_ok=True)
    failed, killed, began = [], 0, time.time()
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.old_pc()
            s.new_pc()
            s.end()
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
