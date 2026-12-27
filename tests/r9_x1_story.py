#!/usr/bin/env python3
"""Random stories of folders that are left out for a while, renamed meanwhile,
and put back; the PC is lost at the end.

A PC with a dozen folders is backed up to two or three drives. Lines come and
go on the skip lists, on the one of every root and on the root's own: a name
(Drafts/), a path (/Drafts/), a name with a wildcard (Dra*/). Folders are
renamed, some again and again, some back, and at times something new gets the
old name. An own record says which folders are out: one that a line named stays
out under any later name, for as long as that line is on its list, and not a
scan longer. After every backup: each file of a folder that is not out is on
the drive, nothing written into one while it was out is on any, the tree shows
which are out, with a line that does it, and those alone.

Then restores to the dates of earlier scans, with and without what was left out
then. Then the PC is lost: the new one has nothing, or an older image of the
files, or a part of them; the database is recovered from any drive, the others
are taken in; the lines may be taken off before or after. All that a folder not
out had at its last backup is named as long as it is older here or missing, and
is here in the end; what a drive has of one that is out comes back in a
restore, as it was when it was left out.

Run as  r9_x1_story.py <brodalf-cli-hw> <empty work folder> [first seed, end]... [--keep]
(cli_fixture is taken from beside the program.)
"""
import json
import os
import random
import shutil
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
FIXTURE = os.path.join(os.path.dirname(CLI), "cli_fixture")
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
SEEDS = [n for a, b in zip(NUMS[::2], NUMS[1::2]) for n in range(a, b)] or list(range(12))
KEEP = "--keep" in sys.argv
NAMES = ["Drafts", "Draw", "Music", "Notes", "Tax", "Trips", "Uni", "Work", "Übung"]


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


class Line:
    """One that the person wrote."""
    def __init__(self, own, text):
        self.own, self.text = own, text

    def fits(self, name):
        p = self.text.strip("/")
        return name.startswith(p[:-1]) if p.endswith("*") else name.lower() == p.lower()

    def names_it(self):
        return "*" not in self.text


class Folder:
    def __init__(self, name):
        self.name = name
        self.out = False      # as of the last scan
        self.cause = None     # the line that named it, whatever its name is now
        self.place = name     # its name when that began
        self.scanned = name   # its name at the last scan


class Story:
    def __init__(self, seed):
        self.r = random.Random(seed)
        self.t = os.path.join(WORK, "s%d" % seed)
        shutil.rmtree(self.t, ignore_errors=True)
        self.drives = ["Red", "Blue", "Green"][:self.r.randint(2, 3)]
        for d in ["pc/Docs", "home", "state", "tmp"] + self.drives:
            os.makedirs(self.p(d))
        self.docs, self.db = self.p("pc/Docs"), self.p("pc/x.brodalf")
        self.log, self.count, self.clock = [], 0, 0
        self.folders, self.lines = [], []
        self.followed = {} # name -> the line of the person that it stands for, what that left out
        self.written = {}  # contents: True once a scan saw it in a folder that is not out
        self.snaps = []    # after each scan: its time, what is in, what is out
        self.last = {}     # what the last backup had
        self.backed = {}   # path -> what the last backup that had it had
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"),
                        BRODALF_TEST_MOUNTS=self.p("none"), BRODALF_TEST_VOLUMES=";".join(self.p(d) for d in self.drives))
        self.pc_is("S0")

    def p(self, *a):
        return os.path.join(self.t, *a)

    def pc_is(self, serial):
        hw = ["%s=WD|D%d|1000000000000|V%d|sd%d|i%d" % (self.p(d), i, i, i, i) for i, d in enumerate(self.drives)]
        self.env["BRODALF_TEST_HW"] = ";".join(hw + ["%s=PC|%s|1000000000000|%s|sdz|iz" % (self.p("pc"), serial, serial)])

    def run(self, *args, ok=(0, 2)):
        r = subprocess.run([CLI, *args], cwd=self.t, env=dict(self.env, BRODALF_TEST_CLOCK=str(self.clock)), stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode("utf-8", "replace")
        self.log.append("$ %s\n%s[%d]" % (" ".join(args).replace(self.t + "/", ""), out.replace(self.t + "/", ""), r.returncode))
        if r.returncode not in ok:
            raise Wrong("exit %d: %s: %s" % (r.returncode, " ".join(args), out[-600:]))
        return out

    # ---- the person

    def text(self):
        self.count += 1
        data = ("contents %d " % self.count).encode() * self.r.randint(1, 4)
        self.written[data] = False
        return data

    def write(self, rel, data=None):
        path = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "wb") as f:
            f.write(data or self.text())
        self.log.append("write " + rel)

    def work(self):
        """In any folder: files edited, added, deleted."""
        for _ in range(self.r.randint(1, 6)):
            f = self.r.choice(self.folders)
            have = sorted(tree(os.path.join(self.docs, f.name)))
            k = self.r.random()
            if have and k < 0.5:
                self.write(f.name + "/" + self.r.choice(have))
            elif len(have) > 1 and k < 0.6:
                rel = f.name + "/" + self.r.choice(have)
                os.unlink(os.path.join(self.docs, rel))
                self.log.append("delete " + rel)
            else:
                self.write(f.name + self.r.choice(["/", "/in/"]) + "n%d.txt" % self.count)

    def rename(self):
        # Mostly one that a line left out.
        f = self.r.choice([x for x in self.folders if x.out] or self.folders if self.r.random() < 0.7 else self.folders)
        taken = {x.name.lower() for x in self.folders} | {x.strip("/").lower() for x in self.own_list()}
        to = f.place if self.r.random() < 0.2 else self.r.choice(["Book", "Novel", "Old", "Best", "Dream", "Zoo"]) + self.r.choice(["", " %d" % self.count])
        if to.lower() in taken:
            return
        os.rename(os.path.join(self.docs, f.name), os.path.join(self.docs, to))
        self.log.append("rename folder %s to %s" % (f.name, to))
        was, f.name = f.name, to
        if self.r.random() < 0.25:
            self.write(was + "/again.txt")  # something new has the old name
            self.folders.append(Folder(was))

    def own_list(self):
        return [x for x in self.run("skip", self.db, "--root", "Docs").splitlines() if x and x[0] != "#"]

    def line_on(self):
        f = self.r.choice(self.folders)
        line = Line(self.r.random() < 0.4, self.r.choice(["%s/", "%s/", "/%s/"]) % f.name)
        if self.r.random() < 0.15:
            line.text = f.name[:3] + "*/"
        if any(x.own == line.own and x.text == line.text for x in self.lines) or (line.own and line.text in self.own_list()):
            return
        self.lines.append(line)
        self.run("skip", self.db, *(["--root", "Docs"] if line.own else []), "--add", line.text)

    def line_off(self):
        if not self.lines:
            return
        line = self.r.choice(self.lines)
        root = ["--root", "Docs"] if line.own else []
        gone = [line]
        if self.r.random() < 0.3:
            gone = [x for x in self.lines if x.own == line.own]
            said = self.run("skip", self.db, *root, "--reset")
            if line.own:
                self.followed = {}  # the list is empty: what followed from another list too
                for f in self.folders:
                    f.cause = f.cause if f.cause and not f.cause.own and f.cause.fits(f.name) else None
        else:
            text = self.run("skip", self.db, *root).splitlines()
            if line.text not in text:
                raise Wrong("the line %s that the person wrote is not on its list any more" % line.text)
            text.remove(line.text)
            with open(self.p("tmp/list"), "w") as f:
                f.write("\n".join(text) + "\n")
            said = self.run("skip", self.db, *root, "--set", self.p("tmp/list"))
        self.lines = [x for x in self.lines if x not in gone]
        for x in self.lines:
            for f in self.folders:
                if x.fits(f.name) and "; %s is backed up again" % f.name in said:
                    raise Wrong("%s is said to be backed up again, and the line %s leaves it out" % (f.name, x.text))
        for name, (cause, place) in list(self.followed.items()):
            if cause in gone:  # another line may leave out what it was
                over = [x for x in self.lines if x.own and x.fits(place)] + [x for x in self.lines if not x.own and x.fits(place)]
                del self.followed[name]
                if over:
                    self.followed[name] = (over[0], place)

    # ---- what a scan is to make of it

    def scanned(self):
        followed = dict(self.followed)
        for f in self.folders:
            fits = [x for x in self.lines if x.own and x.fits(f.name)] + [x for x in self.lines if not x.own and x.fits(f.name)]
            named = [x for x in fits if x.names_it()]
            if f.name in self.followed:
                f.out, (f.cause, f.place) = True, self.followed[f.name]
            elif fits:
                f.out, f.cause, f.place = True, named[0] if named else None, f.name
            elif f.out and f.name != f.scanned and (self.followed.get(f.scanned) or (f.cause, 0))[0] in self.lines:
                again = os.path.lexists(os.path.join(self.docs, f.scanned))
                if f.scanned in self.followed:
                    f.cause, f.place = self.followed[f.scanned]
                    if not again:
                        followed.pop(f.scanned, None)
                    followed[f.name] = (f.cause, f.place)
                elif f.cause.own and f.cause.text.startswith("/") and not again:
                    f.cause.text, f.place = "/%s/" % f.name, f.name  # the person's own line says the new path itself
                else:
                    followed[f.name] = (f.cause, f.place)
            else:
                f.out, f.cause = False, None
            f.scanned = f.name
        self.followed = followed

    def state(self):
        now = tree(self.docs)
        out = {f.name for f in self.folders if f.out}
        inside = {k: v for k, v in now.items() if k.split("/")[0] not in out}
        for v in inside.values():
            self.written[v] = True
        return inside, {k: v for k, v in now.items() if k not in inside}

    def on(self, drive):
        return set(tree(self.p(drive)).values())

    def look(self):
        """The tree shows what is there, and which folders are out."""
        out = self.run("tree", self.db, "--json")
        said = json.loads(out[out.index("\n[") if "\n[" in out else 0:])[0]["children"]
        tops = {}
        for n in said:
            if not n["state"].startswith("deleted") or n.get("left_out"):
                tops[n["name"]] = n
        for f in self.folders:
            n = tops.pop(f.name, None)
            if n is None:
                raise Wrong("the tree does not show the folder %s, which is %s" % (f.name, "out" if f.out else "backed up"))
            if bool(n.get("left_out")) != f.out:
                raise Wrong("the tree says that %s is %s" % (f.name, "backed up" if f.out else "left out"))
            if f.out and not n.get("left_out_by"):
                raise Wrong("the tree does not say why %s is left out" % f.name)
        if [x for x in tops if tops[x]["folder"]]:
            raise Wrong("the tree shows %s, which is not there" % sorted(tops))

    def scan(self, to=()):
        self.clock += self.r.choice((600, 7200, 86400, 5 * 86400))
        if to:
            out = self.run("backup", self.db, *[self.p(d) for d in to], "--scan", "--accept-changes")
        else:
            out = self.run("scan", self.db)
        if "eft as it was" in out:
            raise Wrong("the root was held")
        self.scanned()
        inside, left = self.state()
        self.look()
        self.snaps.append((self.clock, inside, left))
        if not to:
            return
        self.last = inside
        self.backed.update(inside)
        everywhere = [self.on(d) for d in self.drives]
        for d in to:
            for k, v in inside.items():
                if v not in everywhere[self.drives.index(d)]:
                    raise Wrong("%s is not on %s after a backup that says all is well" % (k, d))
        for v, seen in self.written.items():
            if not seen and any(v in x for x in everywhere):
                raise Wrong("%r was written into a folder that is left out, and is on a drive" % v[:16])
        self.clock += 60

    def weeks(self):
        for n in range(self.r.randint(6, 9)):
            f = Folder("Plain %d" % n)
            self.folders.append(f)
            for k in range(3):
                self.write("%s/p%d.txt" % (f.name, k))
        for name in self.r.sample(NAMES, 4):
            self.folders.append(Folder(name))
            for k in range(self.r.randint(1, 3)):
                self.write("%s/f%d.txt" % (name, k))
        self.write("top.txt")
        self.run("new", self.db, self.docs)
        for d in self.drives:
            self.run("drive", self.db, self.p(d), d, "--yes")
        self.scan(self.drives)
        self.images = []
        for _ in range(self.r.randint(4, 9)):
            for _ in range(self.r.randint(1, 3)):
                k = self.r.random()
                if k < 0.35:
                    self.work()
                elif k < 0.6:
                    self.rename()
                elif k < 0.85:
                    self.line_on()
                else:
                    self.line_off()
            if self.r.random() < 0.3:
                self.line_off()
            self.scan(self.r.sample(self.drives, self.r.randint(1, len(self.drives))) if self.r.random() < 0.7 else ())
            if self.r.random() < 0.4:
                shutil.copytree(self.docs, self.p("image%d" % len(self.images)))
                self.images.append(self.p("image%d" % len(self.images)))

    # ---- back to a date

    def back(self):
        when, inside, left = self.r.choice(self.snaps)
        date = time.strftime("%Y-%m-%d %H:%M", time.localtime(time.time() + when + 100))
        held = set().union(*[self.on(d) for d in self.drives])
        for more in ((), ("--without-left-out",)):
            to = self.p("tmp/back")
            shutil.rmtree(to, ignore_errors=True)
            self.run("restore", self.db, to, "--before", date, *more)
            got = tree(to)
            for k, v in inside.items():
                if v in held and got.get(k) != v:
                    raise Wrong("back to %s: %s is %s, and was backed up" % (date, k, "other" if k in got else "not there"))
            extra = [k for k in got if k not in inside and (more or k not in left)]
            # (One deleted or renamed while it was out was seen gone by that scan.)
            if extra:
                raise Wrong("back to %s %s: %s was not there then" % (date, more, extra))

    # ---- the new PC

    def kept(self):
        """What a drive has of the folders that are out, as it was when they were left out."""
        out, now = {f.name for f in self.folders if f.out}, tree(self.docs)
        return {k: v for k, v in self.backed.items() if k.split("/")[0] in out and k in now and k not in self.last}

    def lost(self):
        newest = self.r.choice(self.drives)
        self.scan([newest])
        last, kept = dict(self.last), self.kept()
        rules_first, how = self.r.random() < 0.4, self.r.random()
        shutil.rmtree(self.p("pc"))
        os.makedirs(self.p("pc"))
        self.pc_is("S9")
        if how < 0.35 or not self.images:
            os.makedirs(self.docs)
        else:
            shutil.copytree(self.r.choice(self.images), self.docs)
            if how < 0.6:
                for k in sorted(tree(self.docs)):
                    if self.r.random() < 0.5:
                        os.unlink(os.path.join(self.docs, k))
        self.log.append("---- a new PC, with %d files" % len(tree(self.docs)))
        # (An older copy of the database has the skip lists as they were then, and
        # a take-in leaves them so.)
        first = self.r.choice(self.drives) if rules_first else newest
        self.run("recover", self.p(first), self.db)
        # All that they know: the last backup was to one of them.
        for d in self.drives:
            if d != first:
                self.run("take-in", self.db, self.p(d))
        def off():
            for a in (["--root", "Docs"], []):
                self.run("skip", self.db, *a, "--reset")
        if rules_first:
            off()
        self.clock += 600
        self.settle()
        to = self.p("tmp/all")
        self.run("restore", self.db, to)
        got = tree(to)
        shutil.rmtree(to, ignore_errors=True)
        for k, v in last.items():
            if v not in got.values():
                raise Wrong("after the loss: a restore gives %s of %s" % ("another version" if k in got else "nothing", k))
        for k, v in kept.items():
            if v not in got.values():
                raise Wrong("after the loss: %s, left out: a drive has it, and a restore gives %s" % (k, "another version" if k in got else "nothing"))
        self.named(last)
        self.run("catch-up", self.db)
        self.here(last)
        if not rules_first:
            off()
        self.settle()
        self.run("catch-up", self.db)
        self.settle()
        self.here(last)
        self.here(kept)

    def settle(self):
        if "eft as it was" in self.run("scan", self.db):
            self.run("restore", self.db, self.docs)  # as it asks to
            self.run("scan", self.db)

    def named(self, last):
        """Each that is older here or missing is named."""
        r = subprocess.run([FIXTURE, "sql", self.db, "SELECT rel_path FROM nodes WHERE is_dir=0 AND deleted=0 AND unread>4"], env=self.env, cwd=self.t, capture_output=True, text=True)
        if r.returncode:
            raise Wrong("cannot ask the database: " + r.stderr)
        names = {os.path.basename(x) for x in r.stdout.splitlines()}  # (under an earlier name, in an older image)
        now = tree(self.docs)
        for k, v in last.items():
            if v not in now.values() and os.path.basename(k) not in names:
                raise Wrong("after the loss: %s is %s here, and that is not said" % (k, "older" if k in now else "not"))

    def here(self, want):
        """(Under an earlier name, in an older image, it is said to have that.
        What was written while it was out no backup knows: newer than all.)"""
        now = tree(self.docs)
        for k, v in want.items():
            if v not in now.values() and self.written.get(now.get(k), True):
                raise Wrong("after the loss: %s is %s here in the end" % (k, "older" if k in now else "not"))


def main():
    os.makedirs(WORK, exist_ok=True)
    failed, began = [], time.time()
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.weeks()
            s.back()
            s.back()
            s.lost()
        except Wrong as e:
            failed.append(seed)
            s.log.append("WRONG: %s" % e)
            print("FAIL: seed %d: %s" % (seed, e))
            sys.stdout.flush()
        with open(s.p("story.txt"), "w") as f:
            f.write("\n".join(s.log))
        if not KEEP and seed not in failed:
            shutil.rmtree(s.t)
    print("%d stories, %d wrong%s, %.0f s" % (len(SEEDS), len(failed), " " + str(failed) if failed else "", time.time() - began))
    sys.exit(1 if failed else 0)


if __name__ == "__main__":
    main()
