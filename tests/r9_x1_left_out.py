#!/usr/bin/env python3
"""A folder that was left out for a while is like any other once it is back.

once       left out for one scan and put back: on a new PC with an older image of
           the files, or a part of them, or a restore stopped partway, the same
           is said, and comes back, as of a folder that never was (the judge's
           s14, s15, s16)
dates      restored to a day after it was put back: no file is said to be left
           out, --without-left-out leaves none out, one never backed up is named
repair     a database that has the marks of before, and copies of it on the
           drives: put right when it is opened, recovered or taken in; and the
           audit finds such marks
wait       on a new PC, files a rule leaves out that are not there yet are not
           deleted: a restore brings them; and once the rule is gone they wait
           like the others, an older one that is there too, brought or not
           before the rule came
take-in    what another copy of the database knows of a file that is left out
           there is its last version here
follow     a left-out folder that is renamed, and again: the line BRODALF added
           goes with the one it came from (--reset, --set), and the person's own
           stay; one that no longer has a rule is backed up from the next scan
again      ... with something new under the old name; with another line that
           still leaves out what it was; with one on the root's own list; into a
           bigger root; one of a database from before, where the origin is not
           known, is told of as the list is saved
tree       what is left out is shown as that, and why, in the text and in JSON,
           never backed up or before, by any kind of line

Run as  r9_x1_left_out.py <brodalf-cli-hw> <empty work folder> [--keep]
(cli_fixture is taken from beside the program.)
"""
import json
import os
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = (os.path.abspath(a) for a in sys.argv[1:3])
FIXTURE = os.path.join(os.path.dirname(CLI), "cli_fixture")
DAY = 86400
failures = []
shutil.rmtree(WORK, ignore_errors=True)


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n), "rb") as f:
                out[os.path.relpath(os.path.join(d, n), top)] = f.read().decode("utf-8", "replace")
    return out


class Case:
    def __init__(self, name, files=9):
        self.name, self.clock = name, 0
        for d in ("pc/Docs", "home", "state", "tmp", "Red", "Blue"):
            os.makedirs(self.p(d))
        self.docs, self.db = self.p("pc/Docs"), self.p("pc/x.brodalf")
        self.env = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
        self.env.update(HOME=self.p("home"), TMPDIR=self.p("tmp"), BRODALF_STATE=self.p("state"), BRODALF_LOG=self.p("log"), BRODALF_AUDIT="1",
                        BRODALF_TEST_MOUNTS=self.p("none"), BRODALF_TEST_VOLUMES=self.p("Red") + ";" + self.p("Blue"))
        self.pc_is("S0")
        for i in range(files):
            self.write("f%d" % i, "file %d" % i)

    def p(self, *a):
        return os.path.join(WORK, self.name, *a)

    def pc_is(self, serial):
        self.env["BRODALF_TEST_HW"] = ";".join("%s=Disk|%s|1000000000000|%s|sd%d|i%d" % (self.p(d), s, s, i, i)
                                               for i, (d, s) in enumerate((("pc", serial), ("Red", "R1"), ("Blue", "B1"))))

    def write(self, rel, text):
        path = os.path.join(self.docs, rel)
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w") as f:
            f.write(text)

    def bad(self, what):
        failures.append(self.name)
        print("FAIL: %s: %s" % (self.name, what))

    def run(self, *args, code=0, has=(), hasnt=()):
        r = subprocess.run([CLI, *args], env=dict(self.env, BRODALF_TEST_CLOCK=str(self.clock)), stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=300)
        out = " ".join(r.stdout.decode("utf-8", "replace").replace(self.p() + "/", "").split())
        told = " ".join(args[:1] + args[2:]).replace(self.p() + "/", "")
        if code is not None and r.returncode != code:
            self.bad("%s ended with %d, not %d: %s" % (told, r.returncode, code, out[-700:]))
        for h in has:
            if h not in out:
                self.bad("%s does not say %r: %s" % (told, h, out[-900:]))
        for h in hasnt:
            if h in out:
                self.bad("%s says %r: %s" % (told, h, out[-900:]))
        return out

    def new(self):
        self.run("new", self.db, self.docs)
        for d in ("Red", "Blue"):
            self.run("drive", self.db, self.p(d), d, "--yes")
        self.backup()

    def backup(self, *to, **says):
        return self.run("backup", self.db, *[self.p(d) for d in to or ("Red", "Blue")], "--scan", "--accept-changes", **says)

    def scan(self, **says):
        return self.run("scan", self.db, **says)

    def sql(self, text, ok=True):
        r = subprocess.run([FIXTURE, "sql", self.db, text], env=dict(self.env, BRODALF_AUDIT="0"), capture_output=True, text=True, timeout=60)
        if ok and r.returncode:
            self.bad("cannot ask the database: " + r.stderr)
        return [line.split("\t") for line in r.stdout.splitlines()]

    def same(self, got, want, what):
        if got != want:
            lost = {k: got.get(k) for k in want if got.get(k) != want[k]}
            self.bad("%s: %s; not to be there: %s" % (what, dict(sorted(lost.items())[:5]), sorted(set(got) - set(want))[:5]))

    def restore(self, want, *args, code=0, has=(), hasnt=()):
        to = self.p("out")
        shutil.rmtree(to, ignore_errors=True)
        out = self.run("restore", self.db, to, *args, code=code, has=has, hasnt=hasnt)
        self.same(tree(to), want, "restore " + " ".join(args))
        return out

    def drives(self):
        return {k.split("/Docs/")[-1] for d in ("Red", "Blue") for k in tree(self.p(d)) if "/Docs/" in k}

    def own(self):
        return [x for x in self.run("skip", self.db, "--root", "Docs", "--json") and json.loads(self.raw("skip", self.db, "--root", "Docs", "--json"))["patterns"].splitlines()]

    def raw(self, *args):
        r = subprocess.run([CLI, *args], env=dict(self.env, BRODALF_TEST_CLOCK=str(self.clock)), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
        return r.stdout.decode()

    def nodes(self):
        out = {}
        def walk(n, pre):
            for c in n["children"]:
                out[pre + c["name"]] = c
                if c.get("children"):
                    walk(c, pre + c["name"] + "/")
        walk(json.loads(self.raw("tree", self.db, "--json"))[0], "")
        return out

    def lost(self):
        """The PC is; the new one has an empty Docs."""
        os.rename(self.p("pc"), self.p("dead"))
        os.makedirs(self.docs)
        self.pc_is("S9")


def left_out_for_a_scan(c, line="work/"):
    c.run("skip", c.db, "--add", line)
    c.scan()
    c.run("skip", c.db, "--reset")
    c.scan()


def once():
    for way in ("never", "once"):
        c = Case("once older " + way)
        for i in range(3):
            c.write("work/w%d" % i, "work %d" % i)
        c.new()
        if way == "once":
            left_out_for_a_scan(c)
        old = tree(c.docs)
        c.write("work/w0", "work 0 as handed in")
        c.write("f0", "file 0 newer")
        c.backup()
        last = tree(c.docs)
        c.lost()
        for k, v in old.items():
            c.write(k, v)
        c.run("recover", c.p("Red"), c.p("Blue"), c.db, has=["2 files are not brought up to date yet", "Docs/work/w0: an older version is here", "Docs/f0: an older"])
        c.run("need", c.db, code=2, has=["2 files are not brought up to date yet"])
        c.restore(last)
        c.run("catch-up", c.db)
        c.same(tree(c.docs), last, "brought up to date")

        c = Case("once missing " + way)
        for i in range(3):
            c.write("work/w%d" % i, "work %d" % i)
        c.new()
        if way == "once":
            left_out_for_a_scan(c)
        c.write("work/w0", "work 0 newer")
        c.backup()
        last = tree(c.docs)
        c.lost()
        for k, v in last.items():
            if "/" not in k:
                c.write(k, v)
        c.run("recover", c.p("Red"), c.p("Blue"), c.db, has=["3 files are not brought up to date yet: they are not here"])
        c.scan(has=["0 deleted", "3 files are not brought up to date yet"])
        c.restore(last, hasnt=["not in it"])
        c.run("catch-up", c.db)
        c.same(tree(c.docs), last, "brought up to date")

        c = Case("once stopped " + way)
        for i in range(1500):
            c.write("a/f%d" % i, "a %d" % i)
            c.write("work/w%d" % i, "work %d" % i)
        c.new()
        if way == "once":
            left_out_for_a_scan(c)
            c.write("a/z", "z")
            c.backup()
        last = tree(c.docs)
        c.lost()
        c.run("recover", c.p("Red"), c.db, code=None)
        p = subprocess.Popen([CLI, "restore", c.db, c.docs, "--yes"], env=c.env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        while p.poll() is None and len(tree(c.docs)) < 400:
            time.sleep(0.002)
        p.send_signal(signal.SIGINT)
        p.wait()
        c.scan(has=["0 deleted"], hasnt=["ransomware"], code=None)
        c.run("restore", c.db, c.docs, "--yes", hasnt=["ransomware"])
        c.same(tree(c.docs), last, "restored again")


def dates():
    c = Case("dates")
    for i in range(3):
        c.write("work/w%d" % i, "work %d" % i)
    c.write("late/x", "file 1")  # as another file: a copy of its own only later
    c.write("late/z", "never on a drive")
    day = lambda n: time.strftime("%Y-%m-%d %H:%M", time.localtime(time.time() + n * DAY + 120))
    c.run("new", c.db, c.docs)
    for d in ("Red", "Blue"):
        c.run("drive", c.db, c.p(d), d, "--yes")
    c.scan()
    c.run("skip", c.db, "--root", "Docs", "--add", "/late/")
    c.backup()
    c.clock = 10 * DAY
    c.run("skip", c.db, "--add", "work/")
    c.backup()
    mid = tree(c.docs)
    c.clock = 20 * DAY
    c.run("skip", c.db, "--reset")
    c.run("skip", c.db, "--root", "Docs", "--reset")
    c.scan()
    shutil.rmtree(c.p("pc/Docs/work"))
    shutil.rmtree(c.p("pc/Docs/late"))
    c.clock = 30 * DAY
    c.backup()
    c.clock = 40 * DAY
    want = {k: v for k, v in mid.items() if k != "late/z"}
    for more in ((), ("--without-left-out",)):
        c.restore(want, "--before", day(22), *more, code=None, hasnt=["skip rule"], has=["late/z was not backed up while it was as it was then"])
    c.restore({k: v for k, v in mid.items() if "/" not in k}, "--before", day(12), "--without-left-out", code=None, has=["3 files (18 bytes) that a skip rule leaves out"])


def repair():
    c = Case("repair")
    for i in range(3):
        c.write("work/w%d" % i, "work %d" % i)
    c.new()
    left_out_for_a_scan(c)
    if c.sql("SELECT name FROM nodes WHERE deleted=0 AND (left_out OR deleted_ack) UNION ALL SELECT node_id FROM past WHERE state&3=2"):
        c.bad("the marks stay when a folder is put back")
    # As the version before left them.
    direct = "DROP TRIGGER temp.nodes_past; DROP TRIGGER temp.facts_file; "  # what no writer of the program can do
    def as_before(also=""):
        c.sql(direct + "UPDATE nodes SET left_out=1 WHERE rel_path LIKE 'work/%' AND is_dir=0; UPDATE nodes SET deleted_ack=1 WHERE rel_path='f1';"
              " DELETE FROM meta WHERE key='put_right';" + also)
    def marks():
        return [x[0] for x in c.sql("SELECT COUNT(*) FROM nodes WHERE deleted=0 AND (left_out<>0 OR deleted_ack<>0)")]
    # (The fixture opens it as the program does, so each is asked in one go.)
    r = subprocess.run([FIXTURE, "sql", c.db, direct + "UPDATE nodes SET left_out=1 WHERE rel_path='work/w1'"], env=dict(c.env, BRODALF_AUDIT="1"), capture_output=True, text=True)
    if "left out" not in r.stderr or r.returncode == 0:
        c.bad("the audit does not find a file that is there and marked as left out: %r" % r.stderr)
    as_before()
    if marks() != ["0"]:
        c.bad("the marks are still there after the database was opened: %s" % marks())
    # A copy of it on a drive, and the PC lost.
    old = tree(c.docs)
    as_before()
    shutil.copy(c.db, c.p("tmp/marked"))
    c.write("work/w0", "work 0 newer")
    c.write("work/w9", "work 9")
    c.backup("Red")
    last = tree(c.docs)
    c.lost()
    for k, v in old.items():
        c.write(k, v)
    c.run("recover", c.p("Red"), c.db, code=None, has=["2 files are not brought up to date yet", "Docs/work/w0: an older version"])
    c.run("catch-up", c.db)
    c.same(tree(c.docs), last, "brought up to date")


def wait():
    for there in ("missing", "older"):
        for rule in ("before", "after"):
            c = Case("wait %s %s" % (there, rule))
            for i in range(3):
                c.write("work/w%d" % i, "work %d" % i)
            c.new()
            c.write("work/w0", "work 0 newer")
            c.backup()
            last = tree(c.docs)
            if rule == "before":
                c.run("skip", c.db, "--add", "work/")
                c.backup()
            c.lost()
            for k, v in last.items():
                if "/" not in k:
                    c.write(k, v)
            if there == "older":
                c.write("work/w0", "work 0")
            c.run("recover", c.p("Red"), c.p("Blue"), c.db)
            if rule == "after":
                c.run("skip", c.db, "--add", "work/")
            for _ in range(2):
                c.scan(has=["0 deleted"], hasnt=["not brought up to date"])
            c.restore(last, has=["among them 3 files"], hasnt=["deleted from"])
            n = c.nodes()
            for k in ("work/w0", "work/w1"):
                if not n[k].get("left_out") or bool(n[k].get("not_on_this_pc")) != (there == "missing" or k == "work/w1"):
                    c.bad("the tree says of %s: %s" % (k, n[k]))
            c.run("need", c.db, hasnt=["not brought up to date"])
            c.run("skip", c.db, "--reset")
            c.scan(has=["3 files are not brought up to date yet", "Docs/work/w1: not here", "Docs/work/w0: " + ("an older version is here" if there == "older" else "not here")])
            c.restore(last, hasnt=["not in it"])
            c.run("catch-up", c.db)
            c.same(tree(c.docs), last, "brought up to date")
            c.run("need", c.db, hasnt=["not brought up to date"])
    # The person deletes it on the new PC: then it is deleted.
    c = Case("wait deleted")
    c.write("work/w0", "work 0")
    c.new()
    last = tree(c.docs)
    c.run("skip", c.db, "--add", "work/")
    c.backup()
    c.lost()
    for k, v in last.items():
        c.write(k, v)
    c.run("recover", c.p("Red"), c.p("Blue"), c.db)
    c.scan()
    os.unlink(c.p("pc/Docs/work/w0"))
    c.scan(has=["1 deleted"])
    c.run("skip", c.db, "--reset")
    c.scan(hasnt=["not brought up to date"])
    # What is there is newer than any backup: no word of an older one.
    c = Case("wait newer")
    c.write("work/w0", "work 0")
    c.new()
    last = tree(c.docs)
    c.run("skip", c.db, "--add", "work/")
    c.backup()
    c.lost()
    for k, v in last.items():
        c.write(k, v)
    c.write("work/w0", "work 0, worked on while it was left out")
    c.run("recover", c.p("Red"), c.p("Blue"), c.db)
    c.scan()
    c.run("skip", c.db, "--reset")
    c.backup(hasnt=["not brought up to date", "changed here and"])
    if not [v for v in tree(c.p("Red")).values() if v == "work 0, worked on while it was left out"]:
        c.bad("what was worked on while left out is not backed up")


def take_in():
    c = Case("take-in")
    c.write("work/w0", "work 0")
    c.new()
    c.write("work/w0", "work 0 newer")
    c.backup("Blue")
    last = tree(c.docs)
    c.run("skip", c.db, "--add", "work/")
    c.backup("Blue")
    c.lost()
    for k, v in last.items():
        if "/" not in k:
            c.write(k, v)
    c.run("recover", c.p("Red"), c.db)
    c.run("take-in", c.db, c.p("Blue"))
    c.scan()
    c.restore(last)
    c.run("catch-up", c.db)
    c.same(tree(c.docs), last, "brought up to date")


def follow():
    for how in ("reset", "set", "file"):
        c = Case("follow " + how)
        c.write("Drafts/one", "one")
        c.write("notes/key.txt", "key")
        c.write("Mine/m", "m")
        c.new()
        line = "key.txt" if how == "file" else "Drafts/"
        c.run("skip", c.db, "--add", line)
        c.run("skip", c.db, "--root", "Docs", "--add", "/Mine/")
        c.scan()
        was, names = ("notes/key.txt", ["notes/k2.txt", "k3.txt"]) if how == "file" else ("Drafts", ["Book", "Novel"])
        for to in names:
            os.rename(os.path.join(c.docs, was), os.path.join(c.docs, to))
            c.scan(has=["left out still"])
            was = to
            if how != "file":
                c.write(to + "/secret " + to, "written while it is out")
            c.backup()
        end = "/%s%s" % (was, "" if how == "file" else "/")
        c.same({x: 1 for x in c.own()}, {"/Mine/": 1, end: 1}, "the root's own list")
        if any("secret" in x for x in c.drives()):
            c.bad("what was written while it was left out is on a drive: %s" % sorted(c.drives()))
        n = c.nodes()
        got = {k: n[was].get(k) for k in ("left_out", "left_out_by", "left_out_by_came_from")} if was in n else None
        c.same(got, {"left_out": True, "left_out_by": end, "left_out_by_came_from": line}, "the tree's word on " + was)
        if how == "reset":
            out = json.loads(c.raw("skip", c.db, "--reset", "--json"))
            c.same(out.get("lines_that_went_too"), [{"root": "Docs", "path": was, "line": end, "own_list": True, "came_from": line}], "skip --reset --json")
        else:
            with open(c.p("tmp/list"), "w") as f:
                f.write("*.bak\n")
            c.run("skip", c.db, "--set", c.p("tmp/list"), has=["taken off with it: the line %s" % end])
        c.same({x: 1 for x in c.own()}, {"/Mine/": 1}, "the root's own list, afterwards")
        c.backup(hasnt=["left out still"])
        c.run("need", c.db)
        want = {k: v for k, v in tree(c.docs).items() if not k.startswith("Mine")}
        if set(want) - c.drives():
            c.bad("no longer left out, and on no drive: %s" % sorted(set(want) - c.drives()))
        c.same({k for k, v in c.nodes().items() if v.get("left_out")}, {"Mine", "Mine/m"}, "what the tree shows as left out")


def again():
    c = Case("again")
    c.write("Drafts/one", "one")
    c.new()
    c.run("skip", c.db, "--add", "Drafts/")
    c.scan()
    os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
    c.write("Drafts/two", "something new")
    c.scan()
    os.rename(c.p("pc/Docs/Book"), c.p("pc/Docs/Novel"))
    c.write("Book/three", "something new again")
    c.scan()
    c.same(set(c.own()), {"/Book/", "/Novel/"}, "the root's own list")
    c.run("skip", c.db, "--reset", has=["the line /Book/", "the line /Novel/"])
    c.backup()
    if not {"Drafts/two", "Book/three", "Novel/one"} <= c.drives():
        c.bad("not all on a drive: %s" % sorted(c.drives()))

    # Another line leaves out what it was.
    c = Case("again other")
    c.write("Drafts/one", "one")
    c.new()
    c.run("skip", c.db, "--add", "Drafts/")
    c.scan()
    os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
    c.scan()
    c.run("skip", c.db, "--root", "Docs", "--add", "Dra*/")
    c.run("skip", c.db, "--reset", has=["still left out: Docs/Book, by the line /Book/"], hasnt=["taken off with it"])
    c.scan()
    with open(c.p("tmp/list"), "w") as f:
        f.write("/Book/\n")
    c.run("skip", c.db, "--root", "Docs", "--set", c.p("tmp/list"), has=["taken off with it: the line /Book/"])
    c.same(c.own(), [], "the root's own list")
    # Now the person writes it.
    c.run("skip", c.db, "--root", "Docs", "--add", "/Book/")
    c.run("skip", c.db, "--reset", hasnt=["still left out", "taken off with it"])
    c.same(c.own(), ["/Book/"], "the root's own list, with a line of the person's")

    # Another line leaves out the new name: the one BRODALF had added goes, and
    # it is said that the folder is left out all the same, by which line.
    for where, words in ((["--root", "Docs"], "on the own list of that backup root"), ([], "on the list for every backup root")):
        c = Case("again new name %d" % len(where))
        c.write("Drafts/one", "one")
        c.new()
        c.run("skip", c.db, "--add", "Drafts/")
        c.scan()
        os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
        c.scan()
        c.run("skip", c.db, *where, "--add", "Bo*/")
        with open(c.p("tmp/list"), "w") as f:
            f.write("" if where else "Bo*/\n")
        c.run("skip", c.db, "--set", c.p("tmp/list"), has=["still left out: Docs/Book, by the line Bo*/ " + words], hasnt=["taken off with it", "is backed up again"])
        c.same(c.own(), ["Bo*/"] if where else [], "the root's own list")
        c.backup()
        c.same({k for k in c.drives() if k.startswith("Book")}, set(), "on the drives of the folder still left out")

    # The person writes the line that BRODALF had added.
    c = Case("again theirs")
    c.write("Drafts/one", "one")
    c.new()
    c.run("skip", c.db, "--root", "Docs", "--add", "Drafts/")
    c.scan()
    os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
    c.scan()
    c.run("skip", c.db, "--root", "Docs", "--add", "/Book/", has=["is in the list already"])
    with open(c.p("tmp/list"), "w") as f:
        f.write("/Book/\n")
    c.run("skip", c.db, "--root", "Docs", "--set", c.p("tmp/list"), hasnt=["taken off with it"])
    c.same(c.own(), ["/Book/"], "the root's own list, with a line the person wrote too")

    # On the root's own list; and the root becomes part of a bigger one.
    c = Case("again bigger")
    c.write("Drafts/one", "one")
    c.new()
    c.run("skip", c.db, "--root", "Docs", "--add", "Drafts/")
    c.scan()
    os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
    c.scan()
    os.makedirs(c.p("pc/big"))
    c.run("root-move", c.db, "Docs", c.p("pc"), code=None)
    c.scan(code=None)
    c.same(c.own()[-1:], ["/Docs/Book/"], "the list after the root is the folder above")
    with open(c.p("tmp/list"), "w") as f:
        f.write("/Docs/Book/\n")
    out = c.run("skip", c.db, "--root", "Docs", "--set", c.p("tmp/list"))
    if "taken off with it: the line /Docs/Book/" not in out:
        c.bad("after the root was moved the line does not go with the one it came from: " + out)

    # A database that did not note where such a line came from.
    c = Case("again unknown")
    c.write("Drafts/one", "one")
    c.new()
    c.run("skip", c.db, "--add", "Drafts/")
    c.scan()
    os.rename(c.p("pc/Docs/Drafts"), c.p("pc/Docs/Book"))
    c.scan()
    c.sql("DELETE FROM settings WHERE key LIKE 'skip_followed.%'; DELETE FROM meta WHERE key='put_right'")
    c.run("skip", c.db, "--add", "*.bak", hasnt=["still left out"])
    c.run("skip", c.db, "--reset", has=["still left out: Docs/Book, by the line /Book/ on the own list of that backup root"])
    c.same(c.own(), ["/Book/"], "the root's own list")


def shown():
    c = Case("tree")
    for k in ("Drafts/one", "in/Private/p", "Old stuff/o", "node_modules/n", "in/k"):
        c.write(k, k)
    c.run("new", c.db, c.docs)
    for d in ("Red", "Blue"):
        c.run("drive", c.db, c.p(d), d, "--yes")
    for line in ("Drafts/", "Private/", "Old*/"):
        c.run("skip", c.db, "--add", line)
    c.backup()
    n = c.nodes()
    for k, line in (("Drafts", "Drafts/"), ("in/Private", "Private/"), ("Old stuff", "Old*/")):
        if k not in n or not n[k].get("left_out") or n[k].get("left_out_by") != line:
            c.bad("the tree does not say that %s is left out by %s: %s" % (k, line, n.get(k)))
    if "node_modules" in n:
        c.bad("the tree shows what BRODALF leaves out by itself")
    c.run("tree", c.db, has=["Drafts/ [left out by a skip rule, not backed up: Drafts/]"])
    c.run("skip", c.db, "--reset")
    c.scan()
    if [k for k, v in c.nodes().items() if v.get("left_out")]:
        c.bad("the tree shows a folder as left out that is not")


CASES = [once, dates, repair, wait, take_in, follow, again, shown]


def main():
    os.makedirs(WORK, exist_ok=True)
    for f in CASES:
        try:
            f()
        except Exception as e:  # what a case could not go on from
            failures.append(f.__name__)
            print("FAIL: %s: %r" % (f.__name__, e))
    if not failures and "--keep" not in sys.argv:
        shutil.rmtree(WORK)
    print("%d failure(s)" % len(failures) if failures else "all as it should be")
    sys.exit(1 if failures else 0)


if __name__ == "__main__":
    main()
