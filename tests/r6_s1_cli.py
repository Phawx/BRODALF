#!/usr/bin/env python3
"""The PC is lost, the new one starts from the older drive, and the newer one
comes after it.

- That drive is encrypted and the first one was not: catch-up asks for the
  passphrase, and without it says what waits for it.
- Its newest copy of the database is damaged: take-in goes on to the newest
  one that opens, and says where the files are that only the damaged one knew.
- A recovery ended partway leaves no database that takes the old files here
  for the newest ones.

r6_s1_cli.py <brodalf-cli-hw> <empty work folder>
"""
import json
import os
import pty
import re
import select
import shutil
import signal
import subprocess
import sys
import time

CLI, WORK = os.path.abspath(sys.argv[1]), os.path.abspath(sys.argv[2])
PASS = "correct horse"
failures = []
T = ENV = None


def bad(what, out=""):
    failures.append(what)
    print("FAILED: %s\n%s" % (what, out[-1800:]))


def p(*parts):
    return os.path.join(T, *parts)


def put(path, text):
    os.makedirs(os.path.dirname(p(path)), exist_ok=True)
    with open(p(path), "w") as f:
        f.write(text)


def get(path):
    try:
        with open(p(path)) as f:
            return f.read()
    except OSError:
        return None


def story(name):
    global T, ENV
    T = os.path.join(WORK, name)
    shutil.rmtree(T, ignore_errors=True)
    os.makedirs(T)
    names = ["red", "blue", "green"]
    ENV = {k: v for k, v in os.environ.items() if not k.startswith("BRODALF_")}
    ENV.update(HOME=T, BRODALF_LOG=p("log"),
               BRODALF_TEST_HW=";".join("%s=Disk %s|SN%d|1000000000|VS%d|%s" % (p(n), n, i, i, p(n)) for i, n in enumerate(names)),
               BRODALF_TEST_VOLUMES=";".join(p(n) for n in names))
    for n in names:
        os.makedirs(p(n))


def run(*args, code=(0, 2), has=(), lacks=(), secret=True):
    env = dict(ENV)
    if secret:
        env.update(BRODALF_PASSPHRASE=PASS, BRODALF_NEW_PASSPHRASE=PASS)
    r = subprocess.run([CLI, *args], cwd=T, env=env, stdin=subprocess.DEVNULL, capture_output=True, text=True, timeout=120)
    out = r.stdout + r.stderr
    said = " ".join(args)
    if r.returncode not in (code if isinstance(code, tuple) else (code,)):
        bad("%s: %s: exit %d" % (T, said, r.returncode), out)
    flat = " ".join(out.split())
    for h in has:
        if h not in flat:
            bad("%s: %s does not say %r" % (T, said, h), out)
    for h in lacks:
        if h in flat:
            bad("%s: %s says %r" % (T, said, h), out)
    return r.stdout if "--json" in args else out


def terminal(args, answers):
    """Runs it on a terminal, and types an answer at each question."""
    pid, fd = pty.fork()
    if pid == 0:
        os.chdir(T)
        os.execve(CLI, [CLI, *args], ENV)
    out, asked, end = "", 0, time.time() + 60
    while time.time() < end:
        if not select.select([fd], [], [], 1)[0]:
            continue
        try:
            b = os.read(fd, 4096)
        except OSError:
            break
        if not b:
            break
        out += b.decode("utf-8", "replace")
        if len(re.findall(r"Passphrase[^:\n]*: ", out)) > asked:
            time.sleep(.2)
            os.write(fd, ((answers[asked] if asked < len(answers) else "") + "\n").encode())
            asked += 1
    _, st = os.waitpid(pid, 0)
    return os.waitstatus_to_exitcode(st), out, asked


def same(want):
    for path, text in want.items():
        if get(path) != text:
            bad("%s: %s holds %r, not %r" % (T, path, get(path), text))


def away(*names):
    for n in names:
        os.rename(p(n), p(n + ".away"))


def back(*names):
    for n in names:
        os.rename(p(n + ".away"), p(n))


def copies(drive):
    top = p(drive, "BRODALF")
    d = os.path.join(top, next(n for n in os.listdir(top) if len(n) == 36))
    return [os.path.join(d, n) for n in sorted(os.listdir(d)) if n.startswith("catalog-r")]


def spoil(path, at=None):
    with open(path, "r+b") as f:
        f.seek(0, 2)
        f.seek(f.tell() // 2 if at is None else at)
        f.write(b"\x55" * 200)


def lost_pc(*weeks, red=(), first=("red", "blue")):
    """Blue has the first week, Red all of them, each a backup of its own."""
    for i in range(1, 5):
        put("Docs/f%d.txt" % i, "file %d v1" % i)
    run("new", "pc.brodalf", "Docs")
    run("drive", "pc.brodalf", "red", "Red", *red)
    run("drive", "pc.brodalf", "blue", "Blue")
    run("scan", "pc.brodalf")
    run("backup", "pc.brodalf", *first)
    away("blue")
    for w in weeks:
        time.sleep(1.1)
        for name, text in w.items():
            put("Docs/" + name, text)
        run("backup", "pc.brodalf", "red", "--scan")
    shutil.rmtree(p("Docs"))
    for n in os.listdir(T):
        if n.startswith("pc.brodalf"):
            os.remove(p(n))


def new_pc(**kw):
    """Recovered and restored from Blue; then Red is there too."""
    away("red")
    back("blue")
    run("recover", "blue", "new.brodalf", **kw)
    run("restore", "new.brodalf", "Docs", "--root", "Docs", **kw)
    run("scan", "new.brodalf", **kw)
    back("red")


# ---- the passphrase ---------------------------------------------------------------------------------
WEEK = {"thesis.txt": "thesis v2", "f1.txt": "file 1 v2"}
WAITS = "2 files wait for the passphrase: the only copies of them plugged in now are encrypted"


def sealed_story(name):
    story(name)
    lost_pc(WEEK, red=("--encrypt",))
    new_pc()
    run("take-in", "new.brodalf", "red", has=["2 files are not brought up to date yet"])


sealed_story("asks")
# None given: said, with what to do; nothing is touched.
run("catch-up", "new.brodalf", secret=False, code=2, has=[WAITS, "BRODALF_PASSPHRASE for scripts", "0 files are up to date now"],
    lacks=["the lines above say why"])
j = json.loads(run("catch-up", "new.brodalf", "--json", secret=False, code=2))
if j["files_need_passphrase"] != 2 or j["files_failed"]:
    bad("asks: catch-up --json", json.dumps(j))
same({"Docs/f1.txt": "file 1 v1"})
if any("brodalf-older" in n for n in os.listdir(p("Docs"))):
    bad("asks: a file was put aside for one that waits for the passphrase")
# Left out with Enter; and after a wrong one, asked again.
code, out, asked = terminal(["catch-up", "new.brodalf"], [""])
if code != 2 or asked != 1 or "wait for the passphrase" not in " ".join(out.split()):
    bad("asks: Enter at the question: exit %d, asked %d" % (code, asked), out)
code, out, asked = terminal(["catch-up", "new.brodalf"], ["wrong", PASS])
if code != 0 or asked != 2 or "2 files are up to date now" not in " ".join(out.split()):
    bad("asks: a wrong passphrase, then the right one: exit %d, asked %d" % (code, asked), out)
same({"Docs/thesis.txt": "thesis v2", "Docs/f1.txt": "file 1 v2"})

sealed_story("given")
run("catch-up", "new.brodalf", code=0, has=["2 files are up to date now"], lacks=["passphrase"])
same({"Docs/thesis.txt": "thesis v2", "Docs/f1.txt": "file 1 v2"})

# Some are on a plain drive as well: those come back without it.
story("some")
put("Docs/f1.txt", "file 1 v1")
put("Docs/f2.txt", "file 2 v1")
run("new", "pc.brodalf", "Docs")
run("drive", "pc.brodalf", "red", "Red", "--encrypt")
run("drive", "pc.brodalf", "blue", "Blue")
run("drive", "pc.brodalf", "green", "Green")
run("backup", "pc.brodalf", "red", "blue", "green", "--scan")
away("blue")
time.sleep(1.1)
put("Docs/f1.txt", "file 1 v2")
run("backup", "pc.brodalf", "red", "green", "--scan")
away("green")
time.sleep(1.1)
put("Docs/f2.txt", "file 2 v2")
run("backup", "pc.brodalf", "red", "--scan")
shutil.rmtree(p("Docs"))
new_pc()
back("green")
run("take-in", "new.brodalf", "red")
run("catch-up", "new.brodalf", secret=False, code=2, has=["1 file is up to date now", "1 file waits for the passphrase"])
same({"Docs/f1.txt": "file 1 v2", "Docs/f2.txt": "file 2 v1"})

# Changed here meanwhile: the other version beside it.
story("both")
lost_pc(WEEK, red=("--encrypt",))
new_pc()
put("Docs/f1.txt", "file 1, mine now")
run("scan", "new.brodalf")
run("take-in", "new.brodalf", "red", has=["1 file was changed here, and elsewhere too"])
run("catch-up", "new.brodalf", "--both", secret=False, code=2, has=["1 file waits for the passphrase"])
run("catch-up", "new.brodalf", "--both", has=["the other version was put beside 1 file"])
if sorted(get("Docs/" + n) for n in os.listdir(p("Docs")) if n.startswith("f1")) != ["file 1 v2", "file 1, mine now"]:
    bad("both: not beside: %s" % os.listdir(p("Docs")))

# ---- a damaged copy of the database ------------------------------------------------------------------
W2, W3, W4 = {"thesis.txt": "week 2", "f1.txt": "file 1 v2"}, {"f2.txt": "file 2 v2"}, {"cv.txt": "cv"}
IS_DAMAGED = "is damaged: the one before it on that drive is used"
MAY_BE = "a copy of this database did not open, and the newest before it was saved"
STANDS = {"Docs/thesis.txt": "week 2", "Docs/f1.txt": "file 1 v2", "Docs/f2.txt": "file 2 v2", "Docs/cv.txt": None}


def number(path):
    return re.search(r"catalog-(r\d+-\w+)\.", path).group(1)


for name, at in (("newest", None), ("header", 40)):
    story(name)
    lost_pc(W2, W3, W4)
    spoil(copies("red")[-1], at)
    lost = number(copies("red")[-1])
    new_pc()
    lists = "newest-copies-%s.txt there names" % lost
    out = run("take-in", "new.brodalf", "red", code=0, has=[IS_DAMAGED, "brought in: 2 backups", MAY_BE, lists])
    run("catch-up", "new.brodalf", has=["3 files are up to date now"])
    same(STANDS)
    # Said until it is dealt with, and of the list that names them, also once
    # this database has put its own there; the drive is not offered again.
    run("backup", "new.brodalf", "red", "--scan")
    run("status", "new.brodalf", has=[MAY_BE, lists], lacks=["take-in"])
    run("take-in", "new.brodalf", "red", code=0, has=["nothing to bring in", MAY_BE])
    put("Docs/cv.txt", "cv")
    run("scan", "new.brodalf")
    run("status", "new.brodalf", lacks=[MAY_BE])

story("two")
lost_pc(W2, W3, W4)
for c in copies("red")[-2:]:
    spoil(c)
lost = number(copies("red")[-1])
new_pc()
j = json.loads(run("take-in", "new.brodalf", "red", "--json", code=0))
if j["copies_of_the_database_damaged"] != 2 or j["copies_of_the_database"] != 1 or lost not in j.get("later_files_list", ""):
    bad("two: take-in --json", json.dumps(j))
run("catch-up", "new.brodalf")
same({"Docs/thesis.txt": "week 2", "Docs/f2.txt": "file 2 v1"})

# None that knows more is left: said, and no error for ever.
story("none")
lost_pc(W2)
spoil(copies("red")[-1])
new_pc()
run("take-in", "new.brodalf", "red", code=0, has=["knows all that the other copies there know", MAY_BE])
run("status", "new.brodalf", has=[MAY_BE], lacks=["take-in"])

# Two drives, each with a damaged one that alone knew something: both are
# told of, one after the other.
story("drives")
put("Docs/f1.txt", "file 1 v1")
run("new", "pc.brodalf", "Docs")
run("drive", "pc.brodalf", "red", "Red")
run("drive", "pc.brodalf", "blue", "Blue")
run("backup", "pc.brodalf", "red", "blue", "--scan")
for text, drive in ((W2, "red"), (W4, "red"), (W3, "blue")):
    time.sleep(1.1)
    for n in text:
        put("Docs/" + n, text[n])
    run("backup", "pc.brodalf", drive, "--scan")
os.remove(p("pc.brodalf"))
shutil.rmtree(p("Docs"))
for d in ("red", "blue"):
    spoil(copies(d)[-1])
away("red")
run("recover", "blue", "new.brodalf", has=[MAY_BE])
back("red")
run("take-in", "new.brodalf", "red", has=[MAY_BE, "newest-copies-%s" % number(copies("red")[-1])])
run("catch-up", "new.brodalf", "--keep")
run("status", "new.brodalf", has=[MAY_BE, "newest-copies-%s" % number(copies("blue")[-1])])
run("catch-up", "new.brodalf", "--keep")
run("status", "new.brodalf", lacks=[MAY_BE])


# ---- a recovery ended partway -------------------------------------------------------------------------
def recover_killed():
    """Killed the moment the database has its name."""
    q = subprocess.Popen([CLI, "recover", "red", "new.brodalf"], cwd=T, env=ENV, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    while not os.path.exists(p("new.brodalf")) and q.poll() is None:
        pass
    q.send_signal(signal.SIGKILL)
    q.wait()


story("killed")
for i in range(300):
    put("Docs/many/%d.txt" % i, "file %d" % i)
lost_pc(W2, W4)
for n in os.listdir(p("red", "BRODALF")):
    if len(n) == 36:
        shutil.copytree(p("red", "BRODALF", n, "Docs"), p("Docs"))  # by hand: the first copy of each
recover_killed()
run("scan", "new.brodalf", has=["1 file is not brought up to date yet", "Docs/f1.txt: an older version is here"])
run("catch-up", "new.brodalf", has=["1 file is up to date now"])
same({"Docs/f1.txt": "file 1 v2"})
# The same of newer files that a damaged copy knew.
for n in os.listdir(T):
    if n.startswith("new.brodalf"):
        os.remove(p(n))
spoil(copies("red")[-1])
recover_killed()
run("status", "new.brodalf", has=[MAY_BE])
# Ended before it has its name: nothing is in the way of the next one.
for n in os.listdir(T):
    if n.startswith("new.brodalf"):
        os.remove(p(n))
for n in ("new.brodalf.new", "new.brodalf.new-wal", "new.brodalf.new.lock"):
    put(n, "left by a stop")
run("recover", "red", "new.brodalf")
if [n for n in os.listdir(T) if n.startswith("new.brodalf")] != ["new.brodalf"]:
    bad("killed: left beside the database: %s" % os.listdir(T))

if failures:
    print("%d failed" % len(failures))
    sys.exit(1)
print("ok")
