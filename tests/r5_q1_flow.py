#!/usr/bin/env python3
"""A new PC, step by step, in every order a person may take the steps.

orders   the older drive first, then the newer one, with restore, scan,
         take-in, catch-up, a copy by hand and root-move in any order: each
         file ends as it was last, also one that got contents another file
         had before, one that got a name another had, and two that passed
         their names on; nothing is said to be changed here
away     before anything is on the PC, nothing is said of files on it, and a
         restore into another folder gives the last names and leaves out what
         was deleted
mine     what the person does on the new PC stays: an edit, and a file copied
         over another, whose contents the database knows from elsewhere
cut      a catch-up killed part way, and the folder renamed: what it left is not
         taken for a file of its own
killed   a scan that was killed before it was held against the last backup:
         neither the views nor a restore take what it found for a change
three    three drives, each with a later copy of the database: names that wait
         for one another are given in turn
over     what was deleted there and then here too is no news, wherever the folder is
hand     a folder that got its last name by hand
way      a folder where a file was
lacks    the newest copy of the database is damaged: that newer files are on
         the drive is said until they are here, taken in, or the person says so

Run as  r5_q1_flow.py <brodalf-cli-hw> <empty work folder>  (POSIX only;
cli_fixture is taken from beside the program)
"""
import glob
import json
import os
import shutil
import subprocess
import sys

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
FIXTURE = os.path.join(os.path.dirname(CLI), "cli_fixture")
failures = []
case = ""


def bad(what):
    failures.append(case + ": " + what)
    print("FAIL:", case + ":", what)


def p(*parts):
    return os.path.join(WORK, case, *parts)


def put(path, text):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w") as f:
        f.write(text)


def tree(top):
    out = {}
    for d, _, names in os.walk(top):
        for n in names:
            with open(os.path.join(d, n)) as f:
                out[os.path.relpath(os.path.join(d, n), top)] = f.read()
    return out


def run(*args, code=(0, 2), has=(), lacks=()):
    e = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_") and k != "LD_PRELOAD"}
    e.update(BRODALF_AUDIT="1", HOME=p("home"), TMPDIR=p("home"), BRODALF_STATE=p("home"), BRODALF_LOG=p("log"), BRODALF_TEST_MOUNTS=p("none"), BRODALF_TEST_VOLUMES=";".join(p(d) for d in ("red", "blue", "green")),
             BRODALF_TEST_HW="%s=WD|S1|1000000000000|V1|sdb|i1;%s=WD|S2|1000000000000|V2|sdc|i2;%s=WD|S3|1000000000000|V3|sdd|i3;%s=PC|S0|1000000000000|V0|sda|i0"
             % (p("red"), p("blue"), p("green"), p("pc")))
    r = subprocess.run([CLI] + list(args), env=e, cwd=p(), stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, timeout=120)
    flat = " ".join(r.stdout.split())
    if r.returncode not in code:
        bad("%s: exit %d\n%s" % (" ".join(args), r.returncode, r.stdout))
    for h in has:
        if h not in flat:
            bad("%s lacks %r\n%s" % (" ".join(args), h, r.stdout))
    for h in lacks:
        if h in flat:
            bad("%s says %r\n%s" % (" ".join(args), h, r.stdout))
    return r.stdout


def sql(text):
    r = subprocess.run([FIXTURE, "sql", DB(), text], capture_output=True, text=True, env=dict(os.environ, HOME=p("home"), BRODALF_LOG=p("log")))
    if r.returncode:
        bad("cannot ask the database: " + r.stderr)
    return [line.split("\t") for line in r.stdout.splitlines()]


def DB():
    return p("pc", "x.brodalf")


CLAIMS = ("changed here, and elsewhere", "older version", "earlier name here", "still here though", "not here")


def lost_pc(name):
    """June on both drives, December on Blue alone; then the PC is gone. What
    it held then."""
    global case
    case = name
    shutil.rmtree(p(), ignore_errors=True)
    for d in ("pc/Docs", "red", "blue", "home"):
        os.makedirs(p(d))
    docs = p("pc", "Docs")
    june = {"f%d.txt" % i: "file %d June" % i for i in range(1, 8)}
    june.update({"thesis.txt": "thesis June", "thesis-new.txt": "thesis finished", "gone.txt": "gone", "mv.txt": "to be moved", "one.txt": "one", "two.txt": "two",
                 "Letters/a.txt": "letter a", "Letters/b.txt": "letter b"})
    for k, v in june.items():
        put(os.path.join(docs, k), v)
    run("new", DB(), docs)
    run("drive", DB(), p("red"), "Red", "--new")
    run("drive", DB(), p("blue"), "Blue", "--new")
    run("backup", DB(), p("red"), p("blue"), "--scan")
    os.rename(p("red"), p("red-off"))
    os.replace(docs + "/thesis-new.txt", docs + "/thesis.txt")
    put(docs + "/f1.txt", "file 1 December, longer")
    os.unlink(docs + "/gone.txt")
    os.rename(docs + "/mv.txt", docs + "/moved.txt")
    os.rename(docs + "/two.txt", docs + "/three.txt")
    os.rename(docs + "/Letters", docs + "/Letters old")
    run("backup", DB(), p("blue"), "--scan")
    os.rename(docs + "/one.txt", docs + "/two.txt")  # a name another had
    put(docs + "/mv.txt", "another file under that name")
    put(docs + "/n.txt", "new in December")
    run("backup", DB(), p("blue"), "--scan")
    last = tree(docs)
    shutil.rmtree(p("pc"))
    os.makedirs(p("pc"))
    os.rename(p("blue"), p("blue-off"))
    os.rename(p("red-off"), p("red"))
    return last


def held_in_db():
    """Every version that Blue holds is known."""
    n = sql("SELECT COUNT(DISTINCT v.hash) FROM versions v JOIN copies c ON c.version_id=v.id JOIN media m ON m.id=c.media_id WHERE m.label='Blue' AND c.state='ok'")
    contents = {v for v in tree(glob.glob(p("blue", "BRODALF", "*-*"))[0] + "/Docs").values()}
    for d in glob.glob(p("blue", "BRODALF", "*-*", ".versions")):
        contents |= set(tree(d).values())
    if int(n[0][0]) != len(contents):
        bad("the database knows %s contents on Blue, and there are %d" % (n[0][0], len(contents)))


def step(what):
    docs = p("pc", "Docs")
    if what == "recover":
        run("recover", p("red"), DB())
    elif what == "take-in":
        if os.path.exists(p("blue-off")):
            os.rename(p("blue-off"), p("blue"))
        run("take-in", DB(), p("blue"), lacks=("changed here, and elsewhere",) + (() if os.path.isdir(docs) or os.path.isdir(p("pc", "D2")) else CLAIMS))
    elif what == "restore":
        to = p("pc", "D2") if os.path.isdir(p("pc", "D2")) else docs
        os.makedirs(to, exist_ok=True)
        run("restore", DB(), to, "--root", "Docs")
    elif what == "by-hand":
        shutil.copytree(glob.glob(p("red", "BRODALF", "*-*"))[0] + "/Docs", docs)
    elif what == "root-move":
        os.makedirs(p("pc", "D2"))
        run("root-move", DB(), "Docs", p("pc", "D2"))
    else:
        run(what, DB(), lacks=("changed here, and elsewhere",))


ORDERS = ("restore scan take-in catch-up scan", "take-in restore scan catch-up scan", "take-in scan restore scan catch-up", "restore take-in catch-up scan catch-up",
          "restore take-in scan catch-up scan", "by-hand take-in catch-up scan catch-up", "by-hand take-in scan catch-up scan", "by-hand scan take-in catch-up scan catch-up",
          "root-move take-in restore scan catch-up", "root-move scan take-in restore scan catch-up", "root-move restore scan take-in restore scan catch-up scan", "scan take-in catch-up restore catch-up scan",
          "take-in by-hand scan restore catch-up scan")
for n, order in enumerate(ORDERS):
    last = lost_pc("o%d" % n)
    for what in ["recover"] + order.split():
        step(what)
    now = tree(p("pc", "D2") if os.path.isdir(p("pc", "D2")) else p("pc", "Docs"))
    wrong = {k: now.get(k) for k in last if now.get(k) != last[k]}
    if wrong:
        bad("%s: not as they were last: %s" % (order, wrong))
    left = {r[0] for r in sql("SELECT n.rel_path FROM parted d JOIN nodes n ON n.id=d.node_id WHERE d.kind=3")}
    other = {r[0] for r in sql("SELECT n.rel_path FROM parted d JOIN nodes n ON n.id=d.node_id WHERE d.kind<>3")} | {r[0] for r in sql("SELECT rel_path FROM nodes WHERE is_dir=0 AND unread>=5")}
    if set(now) - set(last) != left or other:
        bad("%s: besides: %s; said to be left: %s, and not done: %s" % (order, set(now) - set(last), left, other))
    held_in_db()

last = lost_pc("away")
step("recover")
step("take-in")
for what in ("scan", "need"):
    run(what, DB(), lacks=CLAIMS)
run("catch-up", DB(), code=(2,), lacks=("every file here is up to date",), has=("folder is not here",))
os.makedirs(p("other"))
run("restore", DB(), p("other"))
if tree(p("other")) != last:
    bad("a restore into another folder gives %s" % sorted(tree(p("other"))))

if os.path.exists(p("other", "Letters")):
    bad("the folder's earlier name was restored too")

last = lost_pc("mine")
step("recover")
step("restore")
docs = p("pc", "Docs")
put(docs + "/f1.txt", "mine, on the new PC")
shutil.copy(docs + "/f3.txt", docs + "/f2.txt")
put(docs + "/f4.txt", "mine as well")
step("take-in")
said = run("scan", DB())
for k in ("f1.txt",):
    if "changed here, and elsewhere" not in said or k not in said:
        bad("that %s was changed here and elsewhere is not said\n%s" % (k, said))
run("catch-up", DB())
run("scan", DB())
now = tree(docs)
for k, v in (("f1.txt", "mine, on the new PC"), ("f2.txt", "file 3 June"), ("f4.txt", "mine as well"), ("thesis.txt", "thesis finished")):
    if now.get(k) != v:
        bad("%s is %r, not %r" % (k, now.get(k), v))

# A catch-up killed with the older file put aside and the last one half
# written; the folder is renamed before the next scan.
last = lost_pc("cut")
step("recover")
step("restore")
step("take-in")
docs = p("pc", "Docs")
for k in ("f1.txt", "thesis.txt"):
    os.rename(os.path.join(docs, k), os.path.join(docs, k + ".brodalf-older"))
    put(os.path.join(docs, k + ".brodalf-tmp"), last[k])
os.rename(docs, p("pc", "D3"))
run("root-move", DB(), "Docs", p("pc", "D3"))
run("scan", DB(), has=("0 moved or renamed",), lacks=("copies kept",))
run("catch-up", DB())
run("scan", DB())
now = tree(p("pc", "D3"))
if {k: now.get(k) for k in last} != last or [k for k in now if ".brodalf-" in k]:
    bad("after a catch-up that was killed: %s" % now)

# As a kill between the files' own transaction and the one that judges them
# leaves the database: the scan's changes, and that it looked.
last = lost_pc("killed")
step("recover")
step("restore")
step("take-in")
sql("INSERT INTO jobs(kind, started_ms, status, changed) VALUES('scan', 1, 'running', 1);"
    " INSERT INTO folder_looks(source_id, job_id) SELECT 1, MAX(id) FROM jobs;"
    " INSERT INTO past(node_id, from_job, to_job, state, version_id, mtime_ns, btime_ns) SELECT id, since, (SELECT MAX(id) FROM jobs), 0, current_version_id, mtime_ns, btime_ns FROM nodes WHERE rel_path IN ('f1.txt','n.txt');"
    " DROP TRIGGER IF EXISTS temp.nodes_past;"
    " UPDATE nodes SET since=(SELECT MAX(id) FROM jobs), (current_version_id, size)=(SELECT id, size FROM versions v WHERE v.node_id=nodes.id ORDER BY id LIMIT 1) WHERE rel_path='f1.txt';"
    " UPDATE nodes SET since=(SELECT MAX(id) FROM jobs), deleted=1 WHERE rel_path='n.txt'")
got = sql("SELECT n.rel_path, n.deleted, n.unread, (SELECT MAX(version_no) FROM versions v WHERE v.node_id=n.id)=(SELECT version_no FROM versions v WHERE v.id=n.current_version_id) FROM nodes n WHERE n.rel_path IN ('f1.txt','n.txt') ORDER BY 1")
if got != [["f1.txt", "0", "5", "1"], ["n.txt", "0", "6", "1"]]:
    bad("what a killed scan found stands as a change: %s" % got)
os.makedirs(p("other"))
run("restore", DB(), p("other"))
if tree(p("other")) != last:
    bad("a restore after a killed scan gives %s" % tree(p("other")))

# ---- the newest copy of the database on the drive does not open
NOTE = "files backed up after that may be on the drive"


def spoilt(name):
    last = lost_pc(name)
    os.rename(p("red"), p("red-off"))
    os.rename(p("blue-off"), p("blue"))
    newest = sorted(glob.glob(p("blue", "BRODALF", "*-*", "catalog-r*")), key=lambda f: f.split("catalog-r")[1])[-1]
    with open(newest, "r+b") as f:
        size = os.path.getsize(newest)
        f.seek(size // 2)
        f.write(bytes(min(512, size // 4)))
    run("recover", p("blue"), DB(), has=(NOTE,))
    return last


last = spoilt("lacks-restored")
docs = p("pc", "Docs")
os.makedirs(docs)
run("restore", DB(), docs, "--root", "Docs", has=(NOTE,))
if tree(docs) == last:
    bad("the case is no case: the older database knows all")
for what in ("scan", "scan", "need", "status"):
    run(what, DB(), has=(NOTE,))
told = run("need", DB(), "--json")
if "later_files_may_be_in" not in json.loads(told[told.index("{"):].splitlines()[0]):
    bad("need --json does not say it")
run("backup", DB(), p("blue"), "--scan")
run("need", DB(), has=(NOTE, "catch-up", "--keep"))
# The files come back by hand, from where the note says: they are known then.
for k, v in last.items():
    put(os.path.join(docs, k), v)
run("scan", DB(), lacks=(NOTE,))
run("need", DB(), lacks=(NOTE,))

spoilt("lacks-said")
docs = p("pc", "Docs")
os.makedirs(docs)
run("restore", DB(), docs, "--root", "Docs")
run("scan", DB(), has=(NOTE,))
run("catch-up", DB(), "--keep")
run("scan", DB(), lacks=(NOTE,))

# Three drives, each with a later copy of the database than the one before. A
# file got the name another had, which has its earlier name here still: its own
# older version is here under its earlier name, and is not missing.
for case in ("three", "three-gone", "three-back"):
    shutil.rmtree(p(), ignore_errors=True)
    for d in ("pc/Docs/old", "red", "blue", "green", "home"):
        os.makedirs(p(d))
    docs = p("pc", "Docs")
    for k in ("one.txt", "two.txt", "keep.txt", "old/x.txt"):
        put(os.path.join(docs, k), k + " at first")
    run("new", DB(), docs)
    for d in ("red", "blue", "green"):
        run("drive", DB(), p(d), d.capitalize(), "--new")
    run("backup", DB(), p("red"), p("blue"), p("green"), "--scan")
    os.rename(docs + "/two.txt", docs + "/old/two.txt")
    put(docs + "/one.txt", "one, longer than it was")
    run("backup", DB(), p("blue"), "--scan")
    os.rename(docs + "/one.txt", docs + "/two.txt")
    if case == "three-back":
        run("scan", DB())
    if case != "three":
        os.unlink(docs + "/two.txt")
    run("backup", DB(), p("green"), "--scan")
    last = tree(docs)
    shutil.rmtree(p("pc"))
    os.makedirs(docs)
    run("recover", p("red"), DB())
    run("restore", DB(), docs, "--root", "Docs")
    run("scan", DB())
    run("take-in", DB(), p("blue"), has=("one.txt: an older version is here", "two.txt: was called old/two.txt"))
    run("take-in", DB(), p("green"), lacks=("not here",))
    run("scan", DB(), has=(" 0 changed",), lacks=("not here",))
    for _ in range(3):
        run("catch-up", DB())
        run("scan", DB())
    now = tree(docs)
    if case != "three":
        run("scan", DB(), has=("still here though deleted",))
        if now.pop("one.txt", "") != "one.txt at first":
            bad("a file deleted there was brought up to date")
    if now != last:
        bad("the files are %r, last were %r" % (now, last))

# Deleted on the lost PC, still here, and then deleted here too; the folder is
# renamed before a scan sees it. And a folder is where a file was.
case = "over"
last = lost_pc(case)
run("recover", p("red"), DB())
docs = p("pc", "Docs")
os.makedirs(docs)
run("restore", DB(), docs, "--root", "Docs")
run("scan", DB())
os.rename(p("blue-off"), p("blue"))
run("take-in", DB(), p("blue"), has=("gone.txt",))
run("catch-up", DB(), has=("still here though", "gone.txt"))
run("scan", DB(), has=("still here though", "gone.txt"))
for name in set(tree(docs)) - set(last):
    os.unlink(os.path.join(docs, name))
os.rename(docs, docs + "2")
run("root-move", DB(), "Docs", docs + "2")
run("scan", DB(), has=(" 0 deleted",), lacks=CLAIMS)
run("catch-up", DB(), lacks=CLAIMS)
if tree(docs + "2") != last:
    bad("the files are %r, last were %r" % (tree(docs + "2"), last))

# The person gives a folder its last name: its files moved, and are no new ones.
case = "hand"
lost_pc(case)
run("recover", p("red"), DB())
docs = p("pc", "Docs")
os.makedirs(docs)
run("restore", DB(), docs, "--root", "Docs")
run("scan", DB())
os.rename(p("blue-off"), p("blue"))
run("take-in", DB(), p("blue"), has=("Letters/a.txt: was called Letters old/a.txt",))
os.rename(docs + "/Letters", docs + "/Letters old")
run("scan", DB(), has=(" 0 new, 0 changed", " 0 deleted"), lacks=("Letters/", "Letters old/a.txt "))

case = "way"
shutil.rmtree(p(), ignore_errors=True)
for d in ("pc/Docs", "red", "blue", "home"):
    os.makedirs(p(d))
docs = p("pc", "Docs")
for k in ("a.txt", "b.txt", "keep.txt"):
    put(os.path.join(docs, k), k + " at first")
run("new", DB(), docs)
run("drive", DB(), p("red"), "Red", "--new")
run("drive", DB(), p("blue"), "Blue", "--new")
run("backup", DB(), p("red"), p("blue"), "--scan")
os.unlink(docs + "/a.txt")
put(docs + "/a.txt/in/b.txt", "in a folder now")
run("backup", DB(), p("blue"), "--scan")
last = tree(docs)
shutil.rmtree(p("pc"))
os.makedirs(docs)
run("recover", p("red"), DB())
run("restore", DB(), docs, "--root", "Docs")
run("scan", DB())
run("take-in", DB(), p("blue"))
run("catch-up", DB(), lacks=CLAIMS)
run("scan", DB(), has=(" 0 changed",), lacks=CLAIMS)
if tree(docs) != last:
    bad("the files are %r, last were %r" % (tree(docs), last))

# ... and the person works on the file here: it stays, whatever has a copy of it.
case = "way-mine"
shutil.rmtree(p(), ignore_errors=True)
for d in ("pc/Docs", "red", "blue", "home"):
    os.makedirs(p(d))
docs = p("pc", "Docs")
for k in ("a.txt", "b.txt", "keep.txt"):
    put(os.path.join(docs, k), k + " at first")
run("new", DB(), docs)
run("drive", DB(), p("red"), "Red", "--new")
run("drive", DB(), p("blue"), "Blue", "--new")
run("backup", DB(), p("red"), p("blue"), "--scan")
os.unlink(docs + "/a.txt")
put(docs + "/a.txt/in/b.txt", "in a folder now")
run("backup", DB(), p("blue"), "--scan")
shutil.rmtree(p("pc"))
os.makedirs(docs)
run("recover", p("red"), DB())
run("restore", DB(), docs, "--root", "Docs")
run("scan", DB())
run("take-in", DB(), p("blue"))
put(docs + "/a.txt", "the person's own work, on the new PC")
run("backup", DB(), p("red"), "--scan")
run("catch-up", DB(), has=("where a folder must go",))
if tree(docs).get("a.txt") != "the person's own work, on the new PC":
    bad("a file worked on here is gone: %r" % tree(docs))

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
shutil.rmtree(WORK, ignore_errors=True)
print("ok")
