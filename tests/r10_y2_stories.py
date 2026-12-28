#!/usr/bin/env python3
"""Random stories of backups that are cut off after they read edited files again.

A PC with a dozen small files and two drives, plain, encrypted or with hidden
names. Files are edited, renamed, moved, deleted, put back to earlier
contents, and others get their names: before the scan, after it, and between a
cut backup and what comes next. Backups go to one drive or both, end or are cut
off at any copy (whole or half files left), drives come and go, scans are cut
too.

A record of its own says what each file held as the last finished scan saw it
(known), and what backups that ran since may have read (alt). After every
command:

- each file the tree calls backed up comes back from the drives, byte for
  byte, as it was known, or as a backup read it since; after a scan, as the scan
  saw it and nothing else;
- when need or a backup says that nothing is left to do, that is so of every
  file;
- the command changed nothing on the PC, and took no contents of the person's
  off a plain drive.

At the end, after a scan and a backup that ended: everything is backed up as
it is on the PC; all that a cut backup had read again and a plain drive holds
is a version in the database; then the database is recovered from any drive,
the other taken in, in either order, and catch-up brings nothing older over a
file.

Run as  r10_y2_stories.py <brodalf-cli-hw> <empty work folder> [first seed, end]... [--keep]
(libkill_at_rename.so is taken from beside the program.)
"""
import json
import os
import random
import shutil
import signal
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
NUMS = [int(a) for a in sys.argv[3:] if a.isdigit()]
KILL = os.path.join(os.path.dirname(CLI), "libkill_at_rename.so")
SEEDS = [n for a, b in zip(NUMS[::2], NUMS[1::2]) for n in range(a, b)] or list(range(12))
KEEP = "--keep" in sys.argv
KINDS = [["--encrypt"], ["--encrypt", "--hide-names"]]
NAMES = ["report", "plan", "notes", "tax", "list"]

IV = (0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19)
PERM = (2, 6, 3, 10, 7, 0, 4, 13, 1, 11, 12, 5, 9, 14, 15, 8)
MIX = ((0, 4, 8, 12), (1, 5, 9, 13), (2, 6, 10, 14), (3, 7, 11, 15), (0, 5, 10, 15), (1, 6, 11, 12), (2, 7, 8, 13), (3, 4, 9, 14))


def blake3(data):
    """Of up to 1024 bytes: the checksum the database has."""
    assert len(data) <= 1024
    cv, blocks = IV, [data[i:i + 64] for i in range(0, len(data), 64)] or [b""]
    for at, b in enumerate(blocks):
        flags = (1 if at == 0 else 0) | (2 | 8 if at == len(blocks) - 1 else 0)
        b0 = b.ljust(64, b"\0")
        m = [int.from_bytes(b0[i:i + 4], "little") for i in range(0, 64, 4)]
        v = list(cv) + list(IV[:4]) + [0, 0, len(b), flags]
        for r in range(7):
            for i, (a, c, d, e) in enumerate(MIX):
                for x, one, two in ((m[2 * i], 16, 12), (m[2 * i + 1], 8, 7)):
                    v[a] = (v[a] + v[c] + x) & 0xffffffff
                    t = v[e] ^ v[a]
                    v[e] = (t >> one | t << (32 - one)) & 0xffffffff
                    v[d] = (v[d] + v[e]) & 0xffffffff
                    t = v[c] ^ v[d]
                    v[c] = (t >> two | t << (32 - two)) & 0xffffffff
            m = [m[i] for i in PERM]
        cv = [v[i] ^ v[i + 8] for i in range(8)]
    return b"".join(x.to_bytes(4, "little") for x in cv).hex()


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
        self.r = random.Random(seed)
        self.t = os.path.join(WORK, "s%d" % seed)
        shutil.rmtree(self.t, ignore_errors=True)
        os.makedirs(self.t)
        self.log = open(os.path.join(self.t, "story.txt"), "w")
        self.db = self.p("a.brodalf")
        self.kind = [[], []]  # (one with a passphrase takes five times as long)
        if self.r.random() < 0.3:
            self.kind[self.r.randint(0, 1)] = self.r.choice(KINDS)
        self.known = {}    # as the last finished scan saw the PC
        self.alt = {}      # what a backup read since
        self.sure = True   # False: a scan was cut, or no scan yet
        self.again = set()  # contents read again by a backup that was cut
        self.old = {}      # path: contents it had
        self.n = 0
        self.up = [True, True]
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
        self.env.update(HOME=self.t, BRODALF_LOG=self.p("log"), BRODALF_STATE_DIR=self.p("state"), BRODALF_AUDIT="1",
                        BRODALF_PASSPHRASE="correct horse", BRODALF_NEW_PASSPHRASE="correct horse",
                        BRODALF_TEST_HW=";".join(["%s=PC|S0|500000000000|PV|8:0|pc" % self.t] +
                                                 ["%s=USB|S%d|1000000000000|V%d|%d:1|d%d" % (self.p("d%d" % i), i + 1, i + 1, i + 9, i) for i in range(2)]))

    def p(self, *parts):
        return os.path.join(self.t, *parts)

    def say(self, *a):
        print(*a, file=self.log, flush=True)

    def pc(self):
        return {"PC/" + k: v for k, v in tree(self.p("PC")).items()}

    def drive(self, i):
        return self.p("d%d" % i) if self.up[i] else self.p("away%d" % i)

    def contents(self, i):
        """The files of the person's on it (as stored)."""
        return {v for k, v in tree(self.drive(i)).items() if k.count("/") > 2 and not k.endswith(".brodalf-tmp")}

    def cli(self, *args, cut=None):
        env = dict(self.env)
        if cut is not None:
            env.update(LD_PRELOAD=KILL, KILL_AT_RENAME_SKIP=str(cut[0]), KILL_AT_RENAME_WHEN=cut[1])
            env.update({"KILL_AT_FLUSH": "a.brodalf-wal", "KILL_AT_FLUSH_SKIP": str(cut[0])} if args[0] == "scan" else
                       {"KILL_AT_RENAME": "*/BRODALF/", "KILL_AT_RENAME_NOT": "-r0"})
        quiet = "--json" in args or args[0] in ("restore", "versions")
        pc, there = (self.pc(), [self.contents(i) for i in range(2)]) if not quiet else (None, None)
        r = subprocess.run([CLI] + list(args), cwd=self.t, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=120)
        out = r.stdout.decode("utf-8", "replace")
        if not quiet:
            self.say("$", *[a.replace(self.t + "/", "") for a in args], cut or "")
            self.say(out + "[%d]" % r.returncode)
            now = self.pc()
            if args[0] == "catch-up":
                pass
            elif now != pc:
                raise Wrong("%s changed the PC: %s" % (args[0], [k for k in set(pc) | set(now) if pc.get(k) != now.get(k)]))
            for i in range(2):
                gone = there[i] - self.contents(i)
                if gone:
                    raise Wrong("%s took %d contents off drive %d" % (args[0], len(gone), i))
        if r.returncode < 0 and cut is None or "audit" in out.lower() and "differ" in out.lower():
            raise Wrong("%s ended with %d: %s" % (args[0], r.returncode, out[-600:]))
        return r.returncode, out

    # -- the person

    def new(self):
        self.n += 1
        return (b"%d " % self.n + bytes(self.r.choices(b"abcdefgh \n", k=self.r.randint(1, 200)))) * self.r.randint(1, 4)

    def write(self, path, data):
        os.makedirs(os.path.dirname(self.p(path)), exist_ok=True)
        if self.r.random() < 0.3 and os.path.exists(self.p(path)):  # as most programs save
            with open(self.p(path) + "~", "wb") as f:
                f.write(data)
            os.replace(self.p(path) + "~", self.p(path))
        else:
            with open(self.p(path), "wb") as f:
                f.write(data)
        self.old.setdefault(path, []).append(data)

    def place(self):
        return "PC/%s%s%d.txt" % (self.r.choice(["", "", "Done/", "Old/"]), self.r.choice(NAMES), self.r.randint(1, 3))

    def person(self, many, on=()):
        """on: files it is more likely about; what: those that were touched."""
        r, touched = self.r, set()
        for _ in range(r.randint(1, many)):
            files = sorted(self.pc())
            f, to = r.choice(files) if files else self.place(), self.place()
            if [k for k in on if k in files] and r.random() < 0.8:
                f = r.choice([k for k in on if k in files])
            what = r.choice((["edit"] * 5 + ["undo"] * 2 if not on else ["edit"] + ["undo"] * 6) +
                            ["rename", "rename", "rename new", "rename new", "replace", "delete", "new", "swap", "copy", "over"])
            touched |= {f, to}
            if not files:
                what = "new"
            self.say("  ", what, f, to)
            if what == "edit":
                self.write(f, self.new())
            elif what == "undo":
                was = [b for b in self.old.get(f, [])[:-1]]
                if f in self.known:
                    was += [self.known[f]] * 3
                if was:
                    self.write(f, r.choice(was))
            elif what in ("rename", "rename new") and not os.path.exists(self.p(to)):
                os.makedirs(os.path.dirname(self.p(to)), exist_ok=True)
                os.rename(self.p(f), self.p(to))
                self.old[to] = list(self.old.get(f, []))
                if what == "rename new":
                    self.write(f, self.new())
            elif what == "replace":
                os.unlink(self.p(f))
                self.write(f, self.new())
            elif what == "delete" and len(files) > 6:
                os.unlink(self.p(f))
            elif what == "new" and not os.path.exists(self.p(to)):
                self.write(to, self.new())
            elif what == "swap" and f != to and os.path.exists(self.p(to)):
                os.rename(self.p(f), self.p("x"))
                os.rename(self.p(to), self.p(f))
                os.rename(self.p("x"), self.p(to))
            elif what == "copy" and f != to:
                with open(self.p(f), "rb") as g:
                    self.write(to, g.read())
            elif what == "over" and f != to and os.path.exists(self.p(to)):
                os.replace(self.p(f), self.p(to))
        return sorted(touched)

    # -- the program

    def scan(self, cut=None):
        code, out = self.cli("scan", self.db, cut=cut)
        now = self.pc()
        if code == 0:
            self.known, self.alt, self.sure = now, {}, True
        elif code == -signal.SIGKILL:
            for k in set(now) | set(self.known):
                self.alt.setdefault(k, set()).update({self.known.get(k), now.get(k)})
            self.sure = False
        else:
            raise Wrong("scan ended with %d: %s" % (code, out[-600:]))

    def backup(self, drives, cut=None):
        now = self.pc()
        for k, v in self.known.items():
            if now.get(k) != v and k in now:
                self.alt.setdefault(k, set()).add(now[k])
                if cut:
                    self.again.add(now[k])
        code, out = self.cli("backup", self.db, *[self.p("d%d" % i) for i in drives], "--accept-changes", *(["--parallel"] if self.r.random() < 0.3 else []), cut=cut)
        if code == -signal.SIGKILL and self.r.random() < 0.4:
            self.say("   (half files)")
            for i in drives:
                for d, _, names in os.walk(self.p("d%d" % i)):
                    for n in names:
                        if n.endswith(".brodalf-tmp"):
                            os.truncate(os.path.join(d, n), os.path.getsize(os.path.join(d, n)) // 2)
        elif code == -signal.SIGKILL:
            pass
        elif code not in (0, 2):
            raise Wrong("backup ended with %d: %s" % (code, out[-600:]))
        return code

    def plug(self, i, up):
        if self.up[i] != up:
            os.rename(self.p("d%d" % i if not up else "away%d" % i), self.p("d%d" % i if up else "away%d" % i))
            self.up[i] = up
            self.say("  drive %d %s" % (i, "plugged in" if up else "away"))

    def right(self, path, data):
        return data == self.known.get(path) or data in self.alt.get(path, ())

    def states(self):
        code, out = self.cli("tree", self.db, "--json")
        if code != 0:
            raise Wrong("tree ended with %d: %s" % (code, out[-600:]))
        states = {}

        def go(pre, ch):
            for c in ch:
                if c["folder"]:
                    go(pre + c["name"] + "/", c["children"])
                else:
                    states[pre + c["name"]] = c["state"]
        for t in json.loads(out[out.index("["):]):
            go(t["root"] + "/", t["children"])
        return states

    def check(self, all_of_it=False):
        states = self.states()
        if self.sure and {k for k, s in states.items() if not s.startswith("deleted")} != set(self.known):
            raise Wrong("the tree has other files: %s" % sorted(set(states) ^ set(self.known)))
        shutil.rmtree(self.p("back"), ignore_errors=True)
        self.cli("restore", self.db, self.p("back"))
        got = {"PC/" + k: v for k, v in tree(self.p("back")).items()} if os.path.isdir(self.p("back")) else {}
        for k, s in states.items():
            if s == "available" and k not in got:
                raise Wrong("%s is called backed up, and does not come back" % k)
            if s == "available" and not self.right(k, got[k]):
                raise Wrong("%s is called backed up, and comes back as %r; it was %r, or %s" % (k, got[k][:20], self.known.get(k, b"")[:20], [(x or b"")[:20] for x in self.alt.get(k, ())]))
            if all_of_it and s != "available" and not s.startswith("deleted"):
                raise Wrong("%s is not backed up: %s" % (k, s))
        code, out = self.cli("need", self.db, "--json")
        n = json.loads(out[out.index("{"):])
        if n["files_at_risk"] == 0 and all(self.up):
            for k in self.known if self.sure else ():
                if not self.right(k, got.get(k)):
                    raise Wrong("need says that nothing is at risk, and %s is not on the drives as it is" % k)

    def versions(self):
        """The checksums of every version of every file, and of each the last."""
        all_of, last = set(), {}
        for k, s in self.states().items():
            code, out = self.cli("versions", self.db, "PC", k[3:], "--json")
            for v in json.loads(out[out.index("["):]):
                all_of.add(v["checksum"])
                if v["current"]:
                    last[k] = v["checksum"]
        code, out = self.cli("deleted", self.db, "--json")
        for d in json.loads(out[out.index("["):]):
            code, out = self.cli("versions", self.db, "PC", d["path"], "--json")
            all_of |= {v["checksum"] for v in json.loads(out[out.index("["):])} if code == 0 else set()
        return all_of, last

    def as_seen(self):
        _, last = self.versions()
        for k, v in self.known.items():
            if last.get(k) != blake3(v):
                raise Wrong("the last version of %s is not what the scan saw" % k)

    def run(self):
        r = self.r
        for i in range(9):
            self.write("PC/%s%d.txt" % (NAMES[i % 5], i % 3 + 1), self.new())
        for i in range(2):
            os.makedirs(self.p("d%d" % i))
        self.cli("new", self.db, self.p("PC"))
        self.cli("target", self.db, "1")
        for i in range(2):
            self.cli("drive", self.db, self.p("d%d" % i), "Red" if i else "Blue", *self.kind[i])
        self.scan()
        for _ in range(r.randint(2, 5)):
            k = r.random()
            if k < 0.35:
                self.plug(r.randint(0, 1), r.random() < 0.6)
            elif k < 0.4:
                self.scan((r.randint(0, 6), "before"))
                self.check()
            on = [i for i in range(2) if self.up[i]]
            if not on:
                self.plug(r.randint(0, 1), True)
                continue
            drives = r.sample(on, r.randint(1, len(on)))
            # Something is to be copied, and is edited since the scan.
            files = self.person(5)
            if r.random() < 0.9:
                self.scan()
            files = self.person(4, files)
            if r.random() < 0.2:
                self.backup(drives)
            else:
                self.backup(drives, (r.choice([0, 0, 0, 0, 1, 2, 3, 5, 8]), r.choice(["before", "after"])))
            if r.random() < 0.8:
                self.person(3, files)
            if r.random() < 0.3:
                self.cli("status", self.db)
            if r.random() < 0.3:
                self.check()
            if r.random() < 0.6:
                self.scan()
                if r.random() < 0.4:
                    self.check()
                    self.as_seen()
            if r.random() < 0.4 and self.backup(drives) == 0:
                self.check(self.sure and all(self.up))
                if not self.alt:
                    self.as_seen()
        self.end()

    def end(self):
        r = self.r
        for i in range(2):
            self.plug(i, True)
        if r.random() < 0.5:
            self.cli("status", self.db)
            self.check()
        self.scan()
        # The drive that has the last word may be one alone.
        last = r.randint(0, 1)
        self.backup([last])
        self.check(True)
        self.as_seen()
        every, _ = self.versions()
        for i in range(2):
            if not self.kind[i]:
                missing = [b for b in self.again & self.contents(i) if blake3(b) not in every]
                if missing and self.states():
                    # Unlisted ones are looked for as a job that writes begins.
                    raise Wrong("read again, whole on drive %d, and no version: %r" % (i, [b[:20] for b in missing]))
        state = self.pc()
        first = r.choice([last, last, 1 - last])
        os.unlink(self.db)
        for x in os.listdir(self.t):
            if x.startswith("a.brodalf"):
                os.unlink(self.p(x))
        self.plug(1 - first, False)
        self.say("--- the database is lost; first drive %d, the last backup is on %d" % (first, last))
        code, out = self.cli("recover", self.p("d%d" % first), self.db)
        if code != 0 and first != last:
            return  # nothing was ever backed up there
        if code != 0:
            raise Wrong("recover: %s" % out[-600:])
        if r.random() < 0.6:
            self.cli("scan", self.db)
        self.plug(1 - first, True)
        self.cli("take-in", self.db, self.p("d%d" % (1 - first)))
        self.cli("scan", self.db)
        self.cli("catch-up", self.db)
        now = self.pc()
        wrong = [k for k in state if now.get(k) != state[k]]
        if first != last:
            # The scan with the older database can take a file for another one of
            # the same contents, moved: that is not what this looks for.
            wrong = [k for k in wrong if now.get(k) in self.again]
        if wrong:
            raise Wrong("catch-up brought other contents: %s" % wrong)


def main():
    os.makedirs(WORK, exist_ok=True)
    assert blake3(b"abc") == "6437b3ac38465133ffb63b75273a8db548c558465d79db03fd359c6cd5bd9d85"
    bad = 0
    for seed in SEEDS:
        s = Story(seed)
        try:
            s.run()
        except Wrong as e:
            bad += 1
            s.say("!!!", e)
            print("FAILED: seed %d: %s" % (seed, e), flush=True)
            s.log.close()
            continue
        s.log.close()
        if not KEEP:
            shutil.rmtree(s.t)
    print("%d stories, %d failed" % (len(SEEDS), bad) if bad else "all %d stories passed" % len(SEEDS))
    sys.exit(1 if bad else 0)


if __name__ == "__main__":
    main()
