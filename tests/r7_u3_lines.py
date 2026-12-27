#!/usr/bin/env python3
"""A database recovered from any copy of it that a drive holds.

One or two drives, plain, encrypted or with hidden names. Weeks of work, each
backed up to its end; on the way the passphrase may be changed, and the PC with
its database may be put back from an image of it, so that the drive holds
copies of two lines of one database. The last backup may be cut off, and some
files may be edited between its scan and it.

Then the PC is lost, and the database is recovered from one of the copies on
the drive, not always the newest:

 - each file comes back as it was when that copy was made, or as the backup
   that was cut off after it had read it again; never as a later version that
   the copy knows nothing of, which nobody could tell the order of;
 - files on the drive that the copy does not know are said, and where a later
   copy that opens is there, that it is to be brought in;
 - nothing is said of a cut-off backup, or of files edited after a scan, where
   there was none;
 - once all is brought in, each file is as one of the two lines had it last,
   and as the one that changed it, where only one did.

Run as  r7_u3_lines.py <brodalf-cli-hw> <empty work folder> [first seed, end] [--keep]
"""
import glob
import os
import random
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
SEEDS = range(*NUMS[:2]) if len(NUMS) > 1 else range(12)
KEEP = "--keep" in sys.argv
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")


class Wrong(Exception):
    pass


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), top)] = f.read()
    return out


class Story:
    def __init__(self, seed):
        self.r = random.Random("lines %d" % seed)
        self.t = os.path.join(WORK, "s%d" % seed)
        shutil.rmtree(self.t, ignore_errors=True)
        for d in ("pc/docs", "home", "tmp", "state", "Red"):
            os.makedirs(self.p(d))
        self.red, self.docs, self.db = self.p("Red"), self.p("pc/docs"), self.p("pc/x.brodalf")
        self.log, self.n = [], 0
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(BRODALF_AUDIT="1", HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"), BRODALF_TEST_MOUNTS=self.p("none"),
                        BRODALF_TEST_VOLUMES=self.red, BRODALF_TEST_HW="%s=WD|R|1000000000000|VR|sdr|ir;%s=PC|P|1000000000000|VP|sdp|ip" % (self.red, self.p("pc")))
        self.secret("correct-horse-0")
        self.copies = {}  # of the database: path -> (line, the files as they were, the passphrase)
        self.later = {}   # what a cut-off backup read again
        self.cut = False

    def p(self, *a):
        return os.path.join(self.t, *a)

    def secret(self, words):
        self.env.update(BRODALF_PASSPHRASE=words, BRODALF_NEW_PASSPHRASE=words)

    def run(self, *args, ok=(0, 2), env={}):
        r = subprocess.run([CLI] + list(args), cwd=self.t, env=dict(self.env, **env), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode("utf-8", "replace")
        self.log.append("$ %s\n%s[%d]" % (" ".join(args).replace(self.t + "/", ""), out.replace(self.t + "/", ""), r.returncode))
        if ok and r.returncode not in ok:
            raise Wrong("exit %d: %s\n%s" % (r.returncode, " ".join(args), out))
        return r.returncode, out

    def write(self, name):
        self.n += 1
        data = b"%d of %s " % (self.n, name.encode()) + b"x" * (self.r.choice((0, self.n, 70000 + self.n)))
        with open(os.path.join(self.docs, name), "wb") as f:
            f.write(data)

    def work(self):
        for _ in range(self.r.randint(1, 5)):
            have = sorted(os.listdir(self.docs))
            if have and self.r.random() < 0.7:
                self.write(self.r.choice(have))
            elif len(have) > 4 and self.r.random() < 0.2:
                os.unlink(os.path.join(self.docs, self.r.choice(have)))
            else:
                self.write("f%d.txt" % self.n)

    def found(self):
        return set(glob.glob(self.red + "/BRODALF/*/catalog-r*.brodalf"))

    def backed_up(self, line, *args, **more):
        was, files = self.found(), tree(self.docs)
        self.run("backup", self.db, self.red, "--accept-changes", *args, **more)
        for path in self.found() - was:
            self.copies[path] = (line, files, self.env["BRODALF_PASSPHRASE"])
        return files

    def story(self):
        r = self.r
        kind = r.choice(([], ["--encrypt"], ["--encrypt", "--hide-names"], ["--encrypt", "--hide-names"]))
        for _ in range(r.randint(3, 6)):
            self.work()
        self.run("new", self.db, self.docs)
        self.run("target", self.db, "1")
        self.run("drive", self.db, self.red, "Red", "--new", *kind)
        for path in self.found():
            self.copies[path] = (0, {}, self.env["BRODALF_PASSPHRASE"])
        self.last = [self.backed_up(0, "--scan")]
        weeks, line, image = r.randint(2, 6), 0, None
        two = r.random() < 0.45
        for week in range(weeks):
            if two and image is None and r.random() < 0.6:
                shutil.copytree(self.p("pc"), self.p("image"), copy_function=shutil.copy2)
                image = (tree(self.docs), self.env["BRODALF_PASSPHRASE"])
            elif image and not line and r.random() < 0.6:
                shutil.rmtree(self.p("pc"))
                shutil.copytree(self.p("image"), self.p("pc"), copy_function=shutil.copy2)
                self.log.append("(the PC is put back from its image)")
                self.secret(image[1])
                self.fork, line = image[0], 1
                self.last.append(image[0])
            elif not image and kind and r.random() < 0.3:
                self.env["BRODALF_NEW_PASSPHRASE"] = "correct-horse-%d" % (week + 1)
                was = self.found()
                self.run("passphrase", self.db)
                self.secret("correct-horse-%d" % (week + 1))
                for path in self.found() - was:
                    self.copies[path] = (line, self.last[line], self.env["BRODALF_PASSPHRASE"])
            self.work()
            self.last[line] = self.backed_up(line, "--scan")
        if r.random() < 0.4:
            self.cut = True
            self.work()
            self.run("scan", self.db)
            seen = tree(self.docs)
            for name in r.sample(sorted(seen), min(len(seen), r.randint(0, 3))):
                self.write(name)
            self.later = {k: v for k, v in tree(self.docs).items() if v != seen.get(k)}
            was = self.found()
            self.run("backup", self.db, self.red, "--accept-changes", ok=(0, 2, -signal.SIGKILL),
                     env={"LD_PRELOAD": KILL, "KILL_AT_RENAME": "*BRODALF", "KILL_AT_RENAME_SKIP": str(r.randint(0, 9))})
            for path in self.found() - was:
                self.copies[path] = (line, seen, self.env["BRODALF_PASSPHRASE"])
            if self.found() - was:
                self.last[line] = seen
        now, self.line = self.env["BRODALF_PASSPHRASE"], line
        shutil.rmtree(self.p("pc"))
        os.makedirs(self.p("pc"))
        # From the newest one of the line used last, or from any.
        path = r.choice(sorted(self.copies))
        of, files, words = self.copies[path]
        self.secret(words)
        new = self.p("pc/new.brodalf")
        out = self.run("recover", path, new)[1]
        flat = " ".join(out.split())
        if not self.cut and "whole files on the drive were not in" in flat and files is self.last[of]:
            raise Wrong("a backup is said to be cut off, and none was")
        if not self.later and "edited after the scan" in flat:
            raise Wrong("files are said to be edited after a scan, and none was")
        code, said = self.run("restore", new, self.p("out"))
        got = tree(self.p("out"))
        named = {k for k in files if "out/%s: restored the version" % k in said or "out/%s was never backed up" % k in said}
        for k in sorted(set(files) | set(got)):
            if got.get(k) == files.get(k) or (k in got and got[k] == self.later.get(k)):
                continue
            if k in files and k in named and code == 2:
                continue
            raise Wrong("%s: restored %s, that copy knew %s" % (k, (got.get(k) or b"nothing")[:30], (files.get(k) or b"nothing")[:30]))
        # What the drive holds that is not known, and a copy that opens knows.
        knows = [p for p, (ln, _, w) in self.copies.items() if ln != of or os.path.basename(p) > os.path.basename(path)]
        if "of a file that this database knows" in " ".join(said.split()):
            if knows and "First bring that in" not in " ".join(said.split()):
                raise Wrong("what knows more is not named")
            if "in the place of" in said and code != 2:
                raise Wrong("files that may be newer are there, and the restore ends with 0")
        for _ in range(3):
            if self.run("take-in", new, "Red", ok=None)[0] not in (0, 2):
                self.secret(now)  # the later copy's is the database's now
                self.run("take-in", new, "Red")
        if self.run("restore", new, self.p("out2"), ok=None)[0] not in (0, 2):
            self.secret(now)
            self.run("restore", new, self.p("out2"))
        got = tree(self.p("out2"))
        for k in sorted(set(got).union(*self.last)):
            may = [last.get(k) for last in self.last]
            if len(self.last) == 2:
                if may[0] == self.fork.get(k):
                    del may[0]
                elif may[1] == self.fork.get(k):
                    del may[1]
            if got.get(k) in may or (k in got and got[k] == self.later.get(k)) or (self.cut and k in self.last[-1]):
                continue
            raise Wrong("with all brought in, %s: restored %s, not one of %s" % (k, (got.get(k) or b"nothing")[:30], [(m or b"nothing")[:30] for m in may]))


def main():
    os.makedirs(WORK, exist_ok=True)
    failed, began = [], time.time()
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.story()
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
